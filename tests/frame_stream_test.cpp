// Pictures over a radio that loses, repeats and reorders what they are cut into.

#include "framework.hpp"

#include "core/net/frame_stream.hpp"

#include <deque>
#include <vector>

using namespace mc;
using namespace mc::net::pad;

namespace {

FrameBytes picture(usize size, u8 seed)
{
    std::vector<u8> bytes(size);
    for (usize i = 0; i < size; ++i) {
        bytes[i] = u8(i * 31 + i / 251 + seed);
    }
    return std::make_shared<const std::vector<u8>>(std::move(bytes));
}

struct Air {
    FrameSender sender;
    FrameReceiver receiver;
    std::deque<std::vector<u8>> there, back;
    u32 now = 100;
    int dropEvery = 0;
    bool backwards = false;
    std::vector<std::vector<u8>> arrived;
    std::vector<int> pictures;

    u32 dice = 1;

    // One in `dropEvery`, by chance: every second one exactly would let each
    // question through and lose each answer, for ever.
    bool lost()
    {
        dice = dice * 1664525u + 1013904223u;
        return dropEvery > 0 && (dice >> 16) % u32(dropEvery) == 0;
    }

    void step(u32 ms = 4)
    {
        now += ms;
        u8 out[1400];
        usize size = 0;
        while (sender.next(now, out, sizeof(out), &size)) {
            if (!lost()) {
                there.emplace_back(out, out + size);
            }
        }
        while (!there.empty()) {
            const std::vector<u8> d = backwards ? there.back() : there.front();
            backwards ? there.pop_back() : there.pop_front();
            if (receiver.receive(d.data(), d.size(), now)) {
                arrived.push_back(receiver.bytes());
                pictures.push_back(receiver.picture());
            }
        }
        while (receiver.next(now, out, sizeof(out), &size)) {
            if (!lost()) {
                back.emplace_back(out, out + size);
            }
        }
        while (!back.empty()) {
            sender.receive(back.front().data(), back.front().size(), now);
            back.pop_front();
        }
    }
    void run(int steps)
    {
        for (int i = 0; i < steps; ++i) {
            step();
        }
    }
};

}  // namespace

TEST(a_picture_arrives_whole_at_every_size)
{
    for (usize size : {usize(1), kPartPayload - 1, kPartPayload, kPartPayload + 1,
                       kPartPayload * 40 + 7, kMaxFrameBytes}) {
        Air air;
        const FrameBytes sent = picture(size, 3);
        air.sender.send(1, sent, air.now);
        air.run(4);
        CHECK_EQ(air.arrived.size(), usize(1));
        CHECK(air.arrived[0] == *sent);
        CHECK_EQ(air.pictures[0], 1);
        CHECK(air.sender.ready(air.now));
        CHECK_EQ(air.sender.stats().frames, 1u);
    }
}

TEST(a_picture_too_big_or_empty_is_not_sent)
{
    Air air;
    air.sender.send(0, picture(kMaxFrameBytes + 1, 0), air.now);
    air.sender.send(0, picture(0, 0), air.now);
    air.sender.send(0, nullptr, air.now);
    air.run(4);
    CHECK(air.arrived.empty());
}

TEST(lost_parts_are_asked_for_again)
{
    for (int run = 0; run < 60; ++run) {
        Air air;
        air.dropEvery = run % 3 == 0 ? 2 : run % 3 == 1 ? 3 : 7;
        air.dice = u32(run);
        const FrameBytes sent = picture(kPartPayload * 30 + 5, 9);
        air.sender.send(0, sent, air.now);
        air.run(500);
        CHECK_EQ(air.arrived.size(), usize(1));
        CHECK(air.arrived[0] == *sent);
        CHECK(air.sender.ready(air.now));
    }
}

TEST(a_picture_lost_altogether_is_tried_again)
{
    Air air;
    const FrameBytes sent = picture(kPartPayload * 5, 1);
    air.dropEvery = 1;
    air.sender.send(0, sent, air.now);
    air.run(3);
    air.dropEvery = 0;
    air.run(60);
    CHECK_EQ(air.arrived.size(), usize(1));
    CHECK(air.arrived[0] == *sent);
}

TEST(parts_may_come_in_any_order)
{
    Air air;
    air.backwards = true;
    const FrameBytes sent = picture(kPartPayload * 12 + 100, 4);
    air.sender.send(0, sent, air.now);
    air.run(3);
    CHECK_EQ(air.arrived.size(), usize(1));
    CHECK(air.arrived[0] == *sent);
}

TEST(only_the_newest_picture_waits)
{
    Air air;
    air.sender.send(0, picture(3000, 1), air.now);
    air.sender.send(0, picture(3000, 2), air.now);
    CHECK(air.sender.full());
    air.sender.send(0, picture(3000, 3), air.now);
    air.run(6);
    CHECK(air.sender.idle());
    CHECK_EQ(air.arrived.size(), usize(2));
    CHECK(air.arrived[1] == *picture(3000, 3));
}

TEST(a_picture_that_will_not_arrive_gives_way)
{
    Air air;
    air.dropEvery = 1;
    air.sender.send(0, picture(3000, 1), air.now);
    CHECK(!air.sender.ready(air.now));
    air.run(2);
    air.sender.send(0, picture(3000, 2), air.now);
    air.run(50);
    air.dropEvery = 0;
    air.run(60);
    CHECK_EQ(air.arrived.size(), usize(1));
    CHECK(air.arrived[0] == *picture(3000, 2));
    CHECK_EQ(air.sender.stats().abandoned, 1u);
}

TEST(a_part_the_radio_refused_goes_out_next_time)
{
    FrameSender sender;
    sender.send(0, picture(kPartPayload * 2, 1), 0);
    u8 out[1400];
    usize size = 0;
    CHECK(sender.next(0, out, sizeof(out), &size));
    CHECK_EQ(int(out[4]), 0);
    sender.putBack();
    CHECK(sender.next(0, out, sizeof(out), &size));
    CHECK_EQ(int(out[4]), 0);
    CHECK_EQ(sender.stats().parts, 1u);
}

// The host stopped sending this one pictures for a while, and began again with a
// new sender.
TEST(a_new_sender_is_not_taken_for_a_straggler)
{
    Air air;
    for (int i = 0; i < 40; ++i) {
        air.sender.send(0, picture(2000, u8(i)), air.now);
        air.run(2);
    }
    CHECK_EQ(air.arrived.size(), usize(40));
    for (const int number : {30000, 60000, 0xFFFF, 12}) {
        air.sender.reset();
        air.sender.startAt(u16(number));
        const usize before = air.arrived.size();
        air.sender.send(0, picture(2000, 99), air.now);
        air.run(2);
        air.sender.send(0, picture(2000, 98), air.now);
        air.run(2);
        CHECK_EQ(air.arrived.size(), before + 2);
    }
}

TEST(broken_parts_are_refused)
{
    FrameReceiver receiver;
    u8 bytes[kPartHeader + kPartPayload] = {0x80, 0, 0, 1, 5, 5, 0};
    CHECK(!receiver.receive(bytes, 20, 0));  // part 5 of 5
    bytes[4] = 0;
    CHECK(!receiver.receive(bytes, 20, 0));  // a short part that is not the last
    CHECK(!receiver.receive(bytes, kPartHeader, 0));
    CHECK(!receiver.receive(nullptr, 0, 0));
    bytes[5] = 0;
    CHECK(!receiver.receive(bytes, 20, 0));  // none of none
    CHECK_EQ(receiver.stats().parts, 0u);
}

// While things move there is always a next one, and it does not wait for the
// answer to the last.
TEST(a_picture_gives_way_once_all_of_it_has_gone_out)
{
    FrameSender sender;
    FrameReceiver receiver;
    u8 out[1400];
    usize size = 0;
    int arrived = 0;
    for (int i = 0; i < 20; ++i) {
        sender.send(0, picture(kPartPayload * 2 + 9, u8(i)), u32(i) * 16);
        while (sender.next(u32(i) * 16, out, sizeof(out), &size)) {
            arrived += receiver.receive(out, size, u32(i) * 16) ? 1 : 0;
        }
        CHECK(!sender.full());
    }
    CHECK_EQ(arrived, 20);
    CHECK(receiver.bytes() == *picture(kPartPayload * 2 + 9, 19));
}
