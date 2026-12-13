#pragma once

// **A picture, many times a second, over a radio that loses things.** What a
// host sends the consoles that are its gamepads (core/net/pad_screen.hpp): each
// picture is complete in itself, cut into datagrams, and put together again at
// the other end.
//
//   host                                  gamepad
//   -- Part 0, 1, 2 ... n -------------->
//                                      <-- Need 1, 7   (parts that never came)
//   -- Part 1, 7 ----------------------->
//                                      <-- Got
//
// **A picture gives way to the next as soon as all of it has gone out once.** It
// is only worth asking again for a part of one that nothing follows -- a menu
// nobody is moving in -- and that one is brought home whole: the gamepad asks
// until it has it, and the host tries again when it hears nothing at all. While
// its parts are still going out the next waits, and is replaced by the newest.
//
// The payload is the port's; nothing here looks inside.

#include "core/util/types.hpp"

#include <memory>
#include <vector>

namespace mc::net::pad {

// first byte, picture, frame number, part, parts
inline constexpr usize kPartHeader = 6;
inline constexpr usize kPartPayload = 1300;
inline constexpr int kMaxParts = 255;
inline constexpr usize kMaxFrameBytes = kPartPayload * usize(kMaxParts);

// One whose parts the radio has not even taken after this long gives way too.
inline constexpr u32 kGiveUpMs = 150;
// Nothing heard about a picture for this long: its first part goes out again.
inline constexpr u32 kNudgeMs = 100;
// How long the gamepad waits for a straggler before it asks.
inline constexpr u32 kAskAfterMs = 10;
// A number up to this far behind is a straggler; further, another sender's.
inline constexpr int kStragglers = 32;

struct FrameStats {
    u32 frames = 0;     // whole ones
    u32 abandoned = 0;  // given up for a newer one
    u32 parts = 0;      // datagrams, the repeated ones too
    u32 repeated = 0;
    u32 bytes = 0;      // of whole frames
    u32 lastMs = 0;     // what the last one took, first part to `Got`
};

using FrameBytes = std::shared_ptr<const std::vector<u8>>;

// **The host's end, for one gamepad.**
class FrameSender {
public:
    void reset();
    // Where its numbers begin. **Somewhere of its own each time**, because the
    // gamepad goes on from the last sender it heard and takes numbers just behind
    // that one's for stragglers.
    void startAt(u16 number) { number_ = number; }

    // Whether a new picture would go out now rather than wait, so that a host
    // makes none that nobody has room for.
    bool ready(u32 nowMs) const;
    // One is on its way and another is behind it.
    bool full() const { return waiting_ != nullptr; }
    // Takes the place of one still waiting. One that is empty or too big is
    // dropped.
    void send(u8 picture, FrameBytes bytes, u32 nowMs);
    // What came back from the gamepad. Anything else is ignored.
    void receive(const u8* data, usize size, u32 nowMs);
    // The next datagram to put on the wire. False when there is none right now.
    bool next(u32 nowMs, u8* out, usize capacity, usize* size);
    // The radio would not take the one `next` just gave: it is given again.
    void putBack();

    const FrameStats& stats() const { return stats_; }
    // Nothing on its way: whatever was sent has arrived.
    bool idle() const { return !active(); }

private:
    bool active() const { return bytes_ != nullptr; }
    bool allOut() const;
    void begin(u8 picture, FrameBytes bytes, u32 nowMs);
    void markAll();

    FrameBytes bytes_;  // the one on its way
    FrameBytes waiting_;
    u8 picture_ = 0, waitingPicture_ = 0;
    u16 number_ = 0;
    int parts_ = 0;
    u32 wanted_[8] = {};  // a bit for each part that still has to go out
    int last_ = -1;       // the part `next` gave last
    u32 startedMs_ = 0;
    u32 heardMs_ = 0;  // something about it went out or came in
    bool first_ = true;  // its parts are going out for the first time
    FrameStats stats_;
};

// **The gamepad's end.**
class FrameReceiver {
public:
    void reset();

    // One datagram, or anything else, which is ignored. True when it completed a
    // picture, which `bytes` and `picture` then hold until the next call.
    bool receive(const u8* data, usize size, u32 nowMs);
    const std::vector<u8>& bytes() const { return done_; }
    u8 picture() const { return donePicture_; }

    // What to say to the host: `Got`, or `Need`.
    bool next(u32 nowMs, u8* out, usize capacity, usize* size);

    const FrameStats& stats() const { return stats_; }

private:
    bool has(int part) const { return (have_[part / 32] >> (part % 32) & 1u) != 0; }

    std::vector<u8> building_;
    std::vector<u8> done_;
    u8 picture_ = 0, donePicture_ = 0;
    u16 number_ = 0;
    bool any_ = false;       // `number_` means something
    bool whole_ = false;     // and it is complete
    bool sayGot_ = false;
    int parts_ = 0, haveCount_ = 0;
    u32 have_[8] = {};
    usize size_ = 0;
    u32 startedMs_ = 0;
    u32 heardMs_ = 0;
    FrameStats stats_;
};

}  // namespace mc::net::pad
