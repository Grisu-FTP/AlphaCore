// A world crossing the room. See local_transfer.hpp.

#include "core/play/local_transfer.hpp"

#include "core/util/worker.hpp"

namespace mc::play {

namespace {

// The halves give their reasons as clauses; on a screen of its own one is a sentence.
std::string sentence(std::string text)
{
    if (text.empty()) {
        return "The transfer stopped.";
    }
    if (text[0] >= 'a' && text[0] <= 'z') {
        text[0] = char(text[0] - 'a' + 'A');
    }
    if (text.back() != '.') {
        text.push_back('.');
    }
    return text;
}

}  // namespace

LocalTransfer::~LocalTransfer()
{
    collectReader();
}

void LocalTransfer::readEntry(void* self)
{
    auto* transfer = static_cast<LocalTransfer*>(self);
    std::string ignored;  // the sender keeps it as its `error`
    transfer->sender_->begin(&ignored);
    transfer->readDone_.store(true, std::memory_order_release);
}

void LocalTransfer::collectReader()
{
    if (reader_ != nullptr) {
        workerJoin()(reader_);
        reader_ = nullptr;
    }
    reading_ = false;
}

void LocalTransfer::offer(const std::string& worldDir, const std::string& worldName)
{
    sender_ = std::make_unique<net::copy::Sender>(fs_, worldDir, worldName);
    reading_ = true;
    if (const WorkerSpawn spawn = workerSpawn()) {
        reader_ = spawn(&LocalTransfer::readEntry, this, WorkerRole::Io);
    }
    if (reader_ == nullptr) {
        readEntry(this);  // slow rather than broken
    }
}

void LocalTransfer::accept(const std::string& savesDir, const std::string& targetName)
{
    receiver_ = std::make_unique<net::copy::Receiver>(fs_, savesDir, targetName);
    node_ = net::link::kHostNode;
}

void LocalTransfer::onMessage(void* self, net::link::Msg kind, const u8* body, usize size)
{
    auto* transfer = static_cast<LocalTransfer*>(self);
    if (kind == net::link::Msg::Away) {
        if (size >= 2) {
            transfer->peer_.grantAway(transfer->nowMs_, u32(body[0]) << 8 | u32(body[1]));
        }
    } else if (transfer->sender_ != nullptr) {
        transfer->sender_->onMessage(kind, body, size);
    } else {
        transfer->receiver_->onMessage(kind, body, size);
    }
}

void LocalTransfer::pumpHalf(u32 nowMs)
{
    if (node_ == 0) {
        return;  // an offer nobody has come for
    }
    if (sender_ != nullptr) {
        sender_->pump(peer_);
    } else {
        receiver_->pump(peer_);
    }
    peer_.flush(nowMs, link_, node_);
}

void LocalTransfer::pump(u32 nowMs)
{
    if (sender_ == nullptr && receiver_ == nullptr) {
        return;
    }
    if (reading_) {
        if (!readDone_.load(std::memory_order_acquire)) {
            return;
        }
        collectReader();
    }
    if (!link_.active() || !failure_.empty()) {
        return;
    }
    if (!linkUp_) {
        linkUp_ = true;
        nowMs_ = nowMs;
        peer_.reset(nowMs);
    }
    // Time this console never saw is not the other one's silence.
    const u32 gap = nowMs - nowMs_;
    if (gap > net::link::kStallMs) {
        peer_.forgive(gap);
    }
    nowMs_ = nowMs;

    u8 datagram[net::link::kMaxDatagram];
    usize size = 0;
    u16 node = 0;
    while (link_.receive(datagram, sizeof(datagram), &size, &node)) {
        if (node_ == 0) {
            node_ = node;
            peer_.reset(nowMs);
            link_.advertise(1);  // taken: one world goes to one console at a time
        }
        if (node != node_) {
            continue;
        }
        heard_ = true;
        if (!peer_.receive(datagram, size, nowMs, &LocalTransfer::onMessage, this)) {
            cancel();
            failure_ = "The other console sent something this one cannot read.";
            return;
        }
    }
    pumpHalf(nowMs);

    if (!finished() && node_ != 0 && peer_.timedOut(nowMs)) {
        const char* why = heard_ ? "the other console stopped answering"
                                 : "the other console did not answer";
        if (sender_ != nullptr) {
            sender_->abandon(why);
        } else {
            receiver_->abandon(why);
        }
    }
}

void LocalTransfer::fail(const std::string& why)
{
    if (!finished()) {
        failure_ = why;
    }
}

void LocalTransfer::cancel()
{
    collectReader();
    // Also after the end: the last word may still be waiting to go out.
    if (sender_ != nullptr) {
        sender_->abandon("the other console cancelled");
    } else if (receiver_ != nullptr) {
        receiver_->abandon("the other console cancelled");
    }
    if (linkUp_ && link_.active()) {
        // The word is behind whatever the window still holds, and one flush is a burst
        // of it. There is no next frame to send the rest in.
        for (int sent = 0; sent <= net::link::kWindow; sent += net::link::kFlushBurst) {
            pumpHalf(nowMs_);
        }
    }
}

bool LocalTransfer::finished() const
{
    if (reading_) {
        return false;  // the sender is the worker's
    }
    return !failure_.empty() || (sender_ != nullptr && sender_->finished())
           || (receiver_ != nullptr && receiver_->finished());
}

bool LocalTransfer::succeeded() const
{
    return finished() && failure_.empty() && progress().stage == net::copy::Stage::Done;
}

net::copy::Progress LocalTransfer::progress() const
{
    if (reading_) {
        return net::copy::Progress();
    }
    return sender_ != nullptr     ? sender_->progress()
           : receiver_ != nullptr ? receiver_->progress()
                                  : net::copy::Progress();
}

std::string LocalTransfer::statusText() const
{
    if (reading_) {
        return "Reading the world...";
    }
    if (!failure_.empty()) {
        return failure_;
    }
    const net::copy::Stage stage = progress().stage;
    if (stage == net::copy::Stage::Failed) {
        return sentence(sender_ != nullptr ? sender_->error() : receiver_->error());
    }
    if (stage == net::copy::Stage::Done) {
        return sending() ? "Sent. The world is still on this console too." : "Imported.";
    }
    if (!linkUp_) {
        return sending() ? "Starting local wireless..." : "Connecting...";
    }
    if (sending() && node_ == 0) {
        return "Waiting for the other console. There, choose Import World and then Local.";
    }
    switch (stage) {
    case net::copy::Stage::Copying:
        return sending() ? "Sending..." : "Receiving...";
    case net::copy::Stage::Finishing:
        return "Waiting for the other console to save it...";
    default:
        return "Connecting...";
    }
}

}  // namespace mc::play
