// Consoles as controllers: who is let in, what a press survives on the way, and
// when the radio is no longer needed.

#include "framework.hpp"

#include "core/net/pad_link.hpp"

#include <deque>
#include <memory>
#include <vector>

using namespace mc;
using namespace mc::net;
using namespace mc::net::pad;

namespace {

struct Frame {
    u16 node;
    std::vector<u8> bytes;
};

// A room: one host and any number of gamepads, and a switch that loses things.
struct Room {
    struct Ear : link::Datagrams {
        Room* room = nullptr;
        u16 self = 0;  // 1 is the host
        std::deque<Frame> inbox;

        bool send(u16 node, const u8* data, usize size) override
        {
            return room->carry(self, node, data, size);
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
    struct Gamepad {
        Ear ear;
        PadClient client;
        bool gone = false;  // the radio knows it left
        bool mute = false;  // nothing gets through, and nobody knows
        Hello hello;
    };

    Ear host;
    PadHost pads;
    std::vector<std::unique_ptr<Gamepad>> gamepads;
    u32 now = 1000;
    int carried = 0;
    int dropEvery = 0;

    Room()
    {
        host.room = this;
        host.self = 1;
        pads.setOpen(true);
        pads.setStyles(0b111);
    }
    Gamepad& add(int token)
    {
        gamepads.push_back(std::make_unique<Gamepad>());
        Gamepad& g = *gamepads.back();
        g.ear.room = this;
        g.ear.self = u16(gamepads.size() + 1);
        g.hello.token[0] = u8(token);
        g.hello.name = "Pad " + std::to_string(token);
        g.client.start(1, g.hello, now);
        return g;
    }
    bool carry(u16 from, u16 to, const u8* data, usize size)
    {
        Gamepad& g = *gamepads[usize((from == 1 ? to : from) - 2)];
        if (g.gone) {
            return false;
        }
        if (g.mute || (dropEvery > 0 && ++carried % dropEvery == 0)) {
            return true;
        }
        (to == 1 ? host : g.ear).inbox.push_back({from, std::vector<u8>(data, data + size)});
        return true;
    }
    void step(u32 ms = 16)
    {
        now += ms;
        for (auto& g : gamepads) {
            Frame f;
            u8 buffer[link::kMaxDatagram];
            usize size = 0;
            u16 node = 0;
            while (g->ear.receive(buffer, sizeof(buffer), &size, &node)) {
                g->client.receive(buffer, size, now);
            }
            g->client.pump(now, g->ear);
        }
        pads.pump(now, host);
    }
    void run(u32 ms)
    {
        for (u32 t = 0; t < ms; t += 16) {
            step();
        }
    }
};

Input holding(u32 buttons)
{
    Input in;
    in.buttons = buttons;
    return in;
}

using Phase = PadClient::Phase;

}  // namespace

TEST(a_gamepad_comes_in_and_is_described)
{
    Room room;
    Room::Gamepad& g = room.add(7);
    g.hello.model = Model::Switch2;
    g.hello.colour[0] = 0x112233;
    g.hello.distance = 11;
    g.client.start(1, g.hello, room.now);
    room.run(100);
    CHECK(g.client.phase() == Phase::Here);
    CHECK_EQ(room.pads.connectedCount(), 1);
    CHECK(room.pads.info(0).name == "Pad 7");
    CHECK(room.pads.info(0).model == Model::Switch2);
    CHECK_EQ(room.pads.info(0).colour[0], 0x112233u);
    CHECK_EQ(int(room.pads.info(0).distance), 11);
    CHECK_EQ(int(g.client.state().player), -1);
    room.pads.setPlace(0, 2, true);
    room.run(50);
    CHECK_EQ(int(g.client.state().player), 2);
    CHECK(g.client.state().menuUp);
}

TEST(four_gamepads_fit_and_a_fifth_is_told_so)
{
    Room room;
    for (int i = 1; i <= 4; ++i) {
        room.add(i);
    }
    room.run(100);
    CHECK_EQ(room.pads.connectedCount(), 4);
    Room::Gamepad& fifth = room.add(5);
    room.run(100);
    CHECK(fifth.client.phase() == Phase::Ended);
    CHECK(!fifth.client.reason().empty());
    CHECK_EQ(room.pads.connectedCount(), 4);
}

TEST(a_stranger_needs_the_pairing_screen_and_a_friend_does_not)
{
    Room room;
    Room::Gamepad& first = room.add(1);
    room.run(100);
    room.pads.setPlace(0, 1, false);
    room.pads.setStyle(0, Style::MirrorScreen);
    room.pads.setOpen(false);
    Room::Gamepad& stranger = room.add(2);
    room.run(100);
    CHECK(stranger.client.phase() == Phase::Ended);
    CHECK_EQ(room.pads.connectedCount(), 1);

    // The first drops off the network and is back on it as another node.
    first.gone = true;
    room.run(link::kKeepAliveMs + 50);
    CHECK_EQ(room.pads.connectedCount(), 0);
    CHECK(room.pads.needed(room.now));
    Room::Gamepad& again = room.add(1);
    room.run(100);
    CHECK(again.client.phase() == Phase::Here);
    CHECK(room.pads.connected(0));
    CHECK(room.pads.style(0) == Style::MirrorScreen);

    // Back even after its place was given up, but not once it was sent away.
    again.gone = true;
    room.run(6000);
    CHECK(!room.pads.needed(room.now));
    Room::Gamepad& later = room.add(1);
    room.run(100);
    CHECK(later.client.phase() == Phase::Here);
    room.pads.dismiss(0, "sent away", room.now, room.host);
    room.run(50);
    CHECK(later.client.phase() == Phase::Ended);
    CHECK(later.client.reason() == "sent away");
    CHECK(!later.client.lost());
    Room::Gamepad& sent = room.add(1);
    room.run(100);
    CHECK(sent.client.phase() == Phase::Ended);
}

TEST(the_radio_is_not_needed_the_moment_the_last_one_says_goodbye)
{
    Room room;
    Room::Gamepad& g = room.add(1);
    room.run(100);
    CHECK(room.pads.needed(room.now));
    g.client.leave(room.now, g.ear);
    room.step();
    CHECK_EQ(room.pads.connectedCount(), 0);
    CHECK(!room.pads.needed(room.now));
}

TEST(a_lost_gamepad_has_five_seconds_to_come_back)
{
    Room room;
    Room::Gamepad& g = room.add(1);
    room.run(100);
    g.mute = true;
    room.run(kPadSilenceMs + 100);
    CHECK_EQ(room.pads.connectedCount(), 0);
    CHECK(room.pads.needed(room.now));
    room.run(kReturnMs + 100);
    CHECK(!room.pads.needed(room.now));
}

TEST(one_the_host_gave_up_on_hears_about_it)
{
    Room room;
    Room::Gamepad& g = room.add(1);
    room.run(100);
    g.mute = true;
    room.run(kPadSilenceMs + 100);
    g.mute = false;
    room.run(link::kKeepAliveMs + 50);
    CHECK(g.client.phase() == Phase::Ended);
    // By accident, so it may try again, and is known by its token.
    CHECK(g.client.lost());
    room.pads.setOpen(false);
    g.client.start(1, g.hello, room.now);
    room.run(100);
    CHECK(g.client.phase() == Phase::Here);
    CHECK(room.pads.connected(0));
}

TEST(only_styles_the_host_can_show_are_offered)
{
    Room room;
    room.pads.setStyles(u8(styleBit(Style::MirrorScreen) | styleBit(Style::GamepadOnly)));
    Room::Gamepad& g = room.add(1);
    room.run(100);
    CHECK(g.client.state().style == Style::MirrorScreen);
    room.pads.cycleStyle(0);
    CHECK(room.pads.style(0) == Style::GamepadOnly);
    room.pads.cycleStyle(0);
    CHECK(room.pads.style(0) == Style::MirrorScreen);
    g.client.requestStyle(Style::DualScreen);
    room.run(100);
    CHECK(room.pads.style(0) == Style::MirrorScreen);
    CHECK(nextStyle(Style::DualScreen, 0) == Style::DualScreen);
}

// Its goodbye never arrived, so to the host the console that knocks is still
// connected.
TEST(one_that_starts_over_is_not_mistaken_for_its_old_connection)
{
    Room room;
    Room::Gamepad& g = room.add(1);
    room.run(300);
    g.client.setInput(holding(1));
    room.step();
    for (int again = 0; again < 3; ++again) {
        g.hello.name = "Again";
        g.client.start(1, g.hello, room.now);
        room.run(300);
        CHECK(g.client.phase() == Phase::Here);
        CHECK_EQ(room.pads.connectedCount(), 1);
        CHECK(room.pads.info(0).name == "Again");
    }
    // Another console that was given the node.
    g.hello.token[0] = 9;
    g.client.start(1, g.hello, room.now);
    room.run(300);
    CHECK(g.client.phase() == Phase::Here);
    CHECK_EQ(room.pads.connectedCount(), 1);
    CHECK_EQ(int(room.pads.info(1).token[0]), 9);
}

TEST(a_host_that_stood_still_blames_nobody)
{
    Room room;
    Room::Gamepad& g = room.add(1);
    room.run(100);
    room.step(8000);
    room.run(200);
    CHECK(g.client.phase() == Phase::Here);
    CHECK_EQ(room.pads.connectedCount(), 1);
}

TEST(a_press_arrives_once_whatever_the_radio_loses)
{
    for (int dropEvery : {0, 2, 3, 5}) {
        Room room;
        Room::Gamepad& g = room.add(1);
        room.run(400);
        room.dropEvery = dropEvery;
        int presses = 0, releases = 0;
        for (int i = 0; i < 60; ++i) {
            // Down for one sample in six.
            g.client.setInput(holding(i % 6 == 0 && i < 48 ? 4u : 0u));
            room.step();
            const InputFold::Frame f = room.pads.takeInput(0, room.now);
            presses += (f.trigger & 4u) != 0 ? 1 : 0;
            releases += (f.release & 4u) != 0 ? 1 : 0;
        }
        CHECK_EQ(presses, 8);
        CHECK_EQ(releases, 8);
    }
}

TEST(repeated_and_late_samples_count_once)
{
    InputFold fold;
    const Input samples[3] = {holding(0), holding(1), holding(0)};
    fold.add(3, samples, 3, 0);
    InputFold::Frame f = fold.take(0);
    CHECK_EQ(f.trigger, 1u);
    CHECK_EQ(f.hold, 1u);  // over already, and still seen for a frame
    fold.add(3, samples, 3, 0);
    fold.add(2, samples, 2, 0);
    f = fold.take(0);
    CHECK_EQ(f.trigger, 0u);
    CHECK_EQ(f.hold, 0u);
    CHECK_EQ(f.release, 1u);
    // Round the corner of the numbers.
    fold.reset();
    const Input down = holding(2);
    const Input up = holding(0);
    fold.add(0xFFFF, &up, 1, 0);
    fold.add(0, &down, 1, 0);
    CHECK_EQ(fold.take(0).trigger, 2u);
}

TEST(a_second_tap_between_two_frames_is_a_second_tap)
{
    InputFold fold;
    Input down = holding(0);
    down.touched = true;
    down.touchX = 100;
    const Input up = holding(0);
    Input again = down;
    again.touchX = 500;
    fold.add(1, &down, 1, 0);
    CHECK(fold.take(0).now.touched);
    // Lifted and down again before the host looks: it sees the lift first.
    fold.add(2, &up, 1, 0);
    fold.add(3, &again, 1, 0);
    CHECK(!fold.take(0).now.touched);
    InputFold::Frame f = fold.take(0);
    CHECK(f.now.touched);
    CHECK_EQ(int(f.now.touchX), 500);
    CHECK(fold.take(0).now.touched);  // and held from there

    // The same when the second is over already too.
    fold.add(4, &up, 1, 0);
    fold.add(5, &down, 1, 0);
    fold.add(6, &up, 1, 0);
    CHECK(!fold.take(0).now.touched);
    f = fold.take(0);
    CHECK(f.now.touched);
    CHECK_EQ(int(f.now.touchX), 100);
    CHECK(!fold.take(0).now.touched);
}

// A press is where the finger landed, not where it had got to.
TEST(a_touch_begins_where_the_finger_came_down)
{
    InputFold fold;
    Input samples[2] = {holding(0), holding(0)};
    samples[0].touched = samples[1].touched = true;
    samples[0].touchX = 40;
    samples[1].touchX = 60;
    fold.add(2, samples, 2, 0);
    CHECK_EQ(int(fold.take(0).now.touchX), 40);
    CHECK_EQ(int(fold.take(0).now.touchX), 60);
}

TEST(a_silent_gamepad_lets_go_of_everything)
{
    InputFold fold;
    Input in = holding(8);
    in.leftY = 30000;
    in.touched = true;
    fold.add(1, &in, 1, 1000);
    CHECK_EQ(fold.take(1000).hold, 8u);
    CHECK_EQ(int(fold.take(1000 + kInputTimeoutMs).now.leftY), 30000);
    const InputFold::Frame f = fold.take(1001 + kInputTimeoutMs);
    CHECK_EQ(f.hold, 0u);
    CHECK_EQ(f.release, 8u);
    CHECK_EQ(int(f.now.leftY), 0);
    CHECK(!f.now.touched);
}

TEST(the_one_holding_it_chooses_the_style)
{
    Room room;
    Room::Gamepad& g = room.add(1);
    room.run(100);
    CHECK(g.client.state().style == Style::DualScreen);
    g.client.requestStyle(Style::GamepadOnly);
    room.run(50);
    CHECK(room.pads.style(0) == Style::GamepadOnly);
    CHECK(g.client.state().style == Style::GamepadOnly);
    room.pads.cycleStyle(0);
    room.run(50);
    CHECK(g.client.state().style == Style::DualScreen);
}

TEST(another_build_is_refused_in_words)
{
    Room room;
    Room::Gamepad& g = room.add(1);
    g.hello.protocol = kProtocol + 1;
    g.client.start(1, g.hello, room.now);
    room.run(100);
    CHECK(g.client.phase() == Phase::Ended);
    CHECK_EQ(room.pads.connectedCount(), 0);
}

TEST(nonsense_off_the_air_is_not_a_gamepad)
{
    Hello hello;
    State state;
    Input samples[kInputHistory];
    u16 newest = 0;
    int count = 0;
    std::vector<u8> bytes;
    Hello whole;
    whole.name = "A";
    encode(whole, &bytes);
    for (usize size = 0; size < bytes.size(); ++size) {
        const std::vector<u8> cut(bytes.begin(), bytes.begin() + std::ptrdiff_t(size));
        CHECK(!decode(cut.data(), cut.size(), &hello));
    }
    const Input one = holding(1);
    encodeInput(1, &one, 1, &bytes);
    for (usize size = 0; size < bytes.size(); ++size) {
        const std::vector<u8> cut(bytes.begin(), bytes.begin() + std::ptrdiff_t(size));
        CHECK(!decodeInput(cut.data(), cut.size(), &newest, samples, &count));
    }
    bytes[2] = 200;  // more samples than there is room for
    CHECK(!decodeInput(bytes.data(), bytes.size(), &newest, samples, &count));
    const u8 style[] = {0, 9, 0, 7};
    CHECK(!decode(style, sizeof(style), &state));
}

TEST(a_gamepad_of_another_game_is_refused)
{
    Room room;
    room.pads.setVersion("a1.1.2");
    Room::Gamepad& other = room.add(1);
    room.run(200);
    CHECK(other.client.phase() == Phase::Ended);
    CHECK(!other.client.lost());

    other.hello.version = "a1.1.2";
    other.hello.distance = 9;
    other.client.start(1, other.hello, room.now);
    room.run(200);
    CHECK(other.client.phase() == Phase::Here);
    CHECK_EQ(int(room.pads.info(0).distance), 9);
}

TEST(a_gamepad_is_told_which_screen_and_world_it_is_sent)
{
    Room room;
    Room::Gamepad& g = room.add(1);
    room.run(100);
    CHECK_EQ(int(g.client.state().screen), 0);
    const u32 arrivals = room.pads.arrivals(0);
    room.pads.setScreen(0, 0x1234, 7, 6, "Faithful \xC3\xA9.zip");
    room.run(100);
    CHECK_EQ(int(g.client.state().screen), 0x1234);
    CHECK_EQ(int(g.client.state().world), 7);
    CHECK_EQ(int(g.client.state().distance), 6);
    CHECK_EQ(g.client.state().pack, std::string("Faithful \xC3\xA9.zip"));

    // It comes back on another connection, and starts from nothing.
    g.client.start(1, g.hello, room.now);
    room.run(100);
    CHECK_EQ(room.pads.arrivals(0), arrivals + 1);
    CHECK_EQ(int(g.client.state().screen), 0);
}

TEST(every_gamepad_is_told_who_else_is_in)
{
    Room room;
    Room::Gamepad& one = room.add(1);
    one.hello.model = Model::Switch2;
    one.hello.colour[0] = 0x00C3E3;
    one.hello.colour[1] = 0xFF4554;
    one.client.start(1, one.hello, room.now);
    room.run(100);
    Room::Gamepad& two = room.add(2);
    room.run(100);
    room.pads.setPlace(0, 2, true);
    room.run(100);
    for (Room::Gamepad* g : {&one, &two}) {
        const State& state = g->client.state();
        CHECK_EQ(int(state.seat), g == &one ? 0 : 1);
        CHECK(state.seats[0].here);
        CHECK(state.seats[0].model == Model::Switch2);
        CHECK_EQ(state.seats[0].colour[0], 0x00C3E3u);
        CHECK_EQ(state.seats[0].colour[1], 0xFF4554u);
        CHECK_EQ(int(state.seats[0].player), 2);
        CHECK(state.seats[1].here);
        CHECK_EQ(int(state.seats[1].player), -1);
        CHECK(!state.seats[2].here && !state.seats[3].here);
    }
    two.client.leave(room.now, two.ear);
    room.run(100);
    CHECK(!one.client.state().seats[1].here);
}

TEST(a_gamepad_nobody_plays_on_can_close_the_pairing_screen)
{
    Room room;
    Room::Gamepad& g = room.add(1);
    room.run(100);
    CHECK(g.client.state().pairing);
    CHECK(!room.pads.takeCloseRequest());
    g.client.requestClosePairing();
    room.run(100);
    CHECK(room.pads.takeCloseRequest());
    CHECK(!room.pads.takeCloseRequest());  // once
    room.pads.setOpen(false);
    room.run(100);
    CHECK(!g.client.state().pairing);
    CHECK(g.client.phase() == Phase::Here);

    // Asked again with nothing to close, and it is not kept for the next time.
    g.client.requestClosePairing();
    room.run(100);
    room.pads.setOpen(true);
    CHECK(!room.pads.takeCloseRequest());
}

TEST(a_state_cut_short_is_not_a_state)
{
    State whole;
    whole.pack = "P";
    whole.seats[3].here = true;
    whole.seats[3].player = 1;
    std::vector<u8> bytes;
    encode(whole, &bytes);
    State back;
    CHECK(decode(bytes.data(), bytes.size(), &back));
    CHECK(back == whole);
    for (usize size = 0; size < bytes.size(); ++size) {
        const std::vector<u8> cut(bytes.begin(), bytes.begin() + std::ptrdiff_t(size));
        CHECK(!decode(cut.data(), cut.size(), &back));
    }
}
