#pragma once

// One console handing a copy of a world to another over a link of the port's own:
// `net::copy`'s two halves with a `Peer` under them, and what a screen says meanwhile.
//
// **Not a session.** Nothing ticks and nobody joins; of a session it shares only the
// link. The console with the world makes the network and waits, the one that wants a
// copy finds it and comes, so the first datagram is always the receiver's: a network
// numbers its consoles as it likes, and that datagram is how the sender learns which
// one it is talking to.
//
// The world is only ever read here. What arrives lands in a staging folder, which is
// no world until all of it is there (core/world/world_transfer.hpp).

#include "core/io/file_system.hpp"
#include "core/net/link.hpp"
#include "core/net/session.hpp"
#include "core/net/world_copy.hpp"
#include "core/play/session_link.hpp"
#include "core/util/types.hpp"

#include <atomic>
#include <memory>
#include <string>

namespace mc::play {

class LocalTransfer {
public:
    // `link` need not be up yet, and must outlive this.
    LocalTransfer(io::FileSystem& fs, SessionLink& link) : fs_(fs), link_(link) {}
    // Waits for the worker of `offer`, and says nothing to the other console: `cancel`.
    ~LocalTransfer();

    LocalTransfer(const LocalTransfer&) = delete;
    LocalTransfer& operator=(const LocalTransfer&) = delete;

    // Reads the world's shape off the card, on a worker: a folder world is thousands of
    // files. Once `reading` is false without `finished`, the network may be made.
    void offer(const std::string& worldDir, const std::string& worldName);
    // Takes what the other console offers, as `targetName`, which is known to be free.
    void accept(const std::string& savesDir, const std::string& targetName);

    // Once a frame, after the link's own `service`.
    void pump(u32 nowMs);
    // The link never came up; `why` is a sentence.
    void fail(const std::string& why);
    // Stops, and tells the other console while there is a link to do it over.
    void cancel();

    bool sending() const { return sender_ != nullptr; }
    bool reading() const { return reading_; }
    bool finished() const;
    bool succeeded() const;
    net::copy::Progress progress() const;
    // For the screen, whole sentences.
    std::string statusText() const;

private:
    static void readEntry(void* self);
    static void onMessage(void* self, net::link::Msg kind, const u8* body, usize size);
    void collectReader();
    void pumpHalf(u32 nowMs);

    io::FileSystem& fs_;
    SessionLink& link_;
    net::link::Peer peer_;

    // One of the two, which is what this object is.
    std::unique_ptr<net::copy::Sender> sender_;
    std::unique_ptr<net::copy::Receiver> receiver_;

    void* reader_ = nullptr;
    std::atomic<bool> readDone_{false};
    bool reading_ = false;

    std::string failure_;  // of the link, before either half had one
    bool linkUp_ = false;
    bool heard_ = false;   // nobody can go quiet before they have spoken
    u16 node_ = 0;
    u32 nowMs_ = 0;
};

}  // namespace mc::play
