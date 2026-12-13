// Pictures over datagrams. See frame_stream.hpp.

#include "core/net/frame_stream.hpp"

#include <cstring>

namespace mc::net::pad {

namespace {

constexpr u8 kPart = 0x80;
constexpr u8 kNeed = 0x81;
constexpr u8 kGot = 0x82;

constexpr usize kNeedHeader = 4;  // kind, frame number, how many
constexpr usize kGotSize = 3;
constexpr int kMaxAsked = 64;

u16 numberAt(const u8* in)
{
    return u16(u16(in[0]) << 8 | in[1]);
}

void putNumber(u8* out, u16 number)
{
    out[0] = u8(number >> 8);
    out[1] = u8(number);
}

int partsOf(usize size)
{
    return int((size + kPartPayload - 1) / kPartPayload);
}

}  // namespace

// ---------------------------------------------------------------------------
// FrameSender

void FrameSender::reset()
{
    *this = FrameSender{};
}

void FrameSender::markAll()
{
    std::memset(wanted_, 0, sizeof(wanted_));
    for (int i = 0; i < parts_; ++i) {
        wanted_[i / 32] |= 1u << (i % 32);
    }
}

bool FrameSender::allOut() const
{
    for (const u32 wanted : wanted_) {
        if (wanted != 0) {
            return false;
        }
    }
    return true;
}

bool FrameSender::ready(u32 nowMs) const
{
    return !active() || allOut() || u32(nowMs - startedMs_) >= kGiveUpMs;
}

void FrameSender::begin(u8 picture, FrameBytes bytes, u32 nowMs)
{
    if (active()) {
        ++stats_.abandoned;
    }
    bytes_ = std::move(bytes);
    picture_ = picture;
    ++number_;
    parts_ = partsOf(bytes_->size());
    last_ = -1;
    startedMs_ = heardMs_ = nowMs;
    first_ = true;
    markAll();
}

void FrameSender::send(u8 picture, FrameBytes bytes, u32 nowMs)
{
    if (bytes == nullptr || bytes->empty() || bytes->size() > kMaxFrameBytes) {
        return;
    }
    if (ready(nowMs)) {
        waiting_.reset();
        begin(picture, std::move(bytes), nowMs);
        return;
    }
    waiting_ = std::move(bytes);
    waitingPicture_ = picture;
}

void FrameSender::receive(const u8* data, usize size, u32 nowMs)
{
    if (!active() || size < kGotSize || numberAt(data + 1) != number_) {
        return;
    }
    if (data[0] == kGot) {
        ++stats_.frames;
        stats_.bytes += u32(bytes_->size());
        stats_.lastMs = nowMs - startedMs_;
        bytes_.reset();
        if (waiting_ != nullptr) {
            begin(waitingPicture_, std::move(waiting_), nowMs);
            waiting_.reset();
        }
        return;
    }
    if (data[0] != kNeed || size < kNeedHeader || size - kNeedHeader < data[3]) {
        return;
    }
    heardMs_ = nowMs;
    for (int i = 0; i < int(data[3]); ++i) {
        const int part = data[kNeedHeader + usize(i)];
        if (part < parts_) {
            wanted_[part / 32] |= 1u << (part % 32);
        }
    }
}

bool FrameSender::next(u32 nowMs, u8* out, usize capacity, usize* size)
{
    if (active() && waiting_ != nullptr && ready(nowMs)) {
        begin(waitingPicture_, std::move(waiting_), nowMs);
        waiting_.reset();
    }
    if (!active()) {
        return false;
    }
    int part = -1;
    for (int i = 0; i < parts_; ++i) {
        if ((wanted_[i / 32] >> (i % 32) & 1u) != 0) {
            part = i;
            break;
        }
    }
    if (part < 0) {
        first_ = false;
        // Not a word since the last part: either all of it was lost, or `Got`
        // was. One part is enough to be told which.
        if (u32(nowMs - heardMs_) < kNudgeMs) {
            return false;
        }
        part = 0;
    }
    const usize from = usize(part) * kPartPayload;
    const usize length =
        bytes_->size() - from < kPartPayload ? bytes_->size() - from : kPartPayload;
    if (capacity < kPartHeader + length) {
        return false;
    }
    out[0] = kPart;
    out[1] = picture_;
    putNumber(out + 2, number_);
    out[4] = u8(part);
    out[5] = u8(parts_);
    std::memcpy(out + kPartHeader, bytes_->data() + from, length);
    *size = kPartHeader + length;
    wanted_[part / 32] &= ~(1u << (part % 32));
    last_ = part;
    heardMs_ = nowMs;
    ++stats_.parts;
    stats_.repeated += first_ ? 0 : 1;
    return true;
}

void FrameSender::putBack()
{
    if (active() && last_ >= 0) {
        wanted_[last_ / 32] |= 1u << (last_ % 32);
        --stats_.parts;
        stats_.repeated -= first_ ? 0 : 1;
        last_ = -1;
    }
}

// ---------------------------------------------------------------------------
// FrameReceiver

void FrameReceiver::reset()
{
    *this = FrameReceiver{};
}

bool FrameReceiver::receive(const u8* data, usize size, u32 nowMs)
{
    if (size <= kPartHeader || size > kPartHeader + kPartPayload || data[0] != kPart) {
        return false;
    }
    const u16 number = numberAt(data + 2);
    const int part = data[4], parts = data[5];
    const usize length = size - kPartHeader;
    // Every part is full but the last.
    if (part >= parts || (part < parts - 1 && length != kPartPayload)) {
        return false;
    }
    if (any_ && number == number_) {
        if (whole_) {
            sayGot_ = true;  // it did not hear the first one
            return false;
        }
        if (parts != parts_) {
            return false;
        }
    } else {
        if (any_ && int(u16(number_ - number)) <= kStragglers) {
            return false;
        }
        if (any_ && !whole_) {
            ++stats_.abandoned;
        }
        any_ = true;
        whole_ = false;
        sayGot_ = false;
        number_ = number;
        picture_ = data[1];
        parts_ = parts;
        haveCount_ = 0;
        std::memset(have_, 0, sizeof(have_));
        building_.resize(usize(parts) * kPartPayload);
        size_ = 0;
        startedMs_ = nowMs;
    }
    heardMs_ = nowMs;
    ++stats_.parts;
    if (has(part)) {
        ++stats_.repeated;
        return false;
    }
    std::memcpy(building_.data() + usize(part) * kPartPayload, data + kPartHeader, length);
    have_[part / 32] |= 1u << (part % 32);
    if (part == parts - 1) {
        size_ = usize(part) * kPartPayload + length;
    }
    if (++haveCount_ < parts_) {
        return false;
    }
    whole_ = true;
    sayGot_ = true;
    building_.resize(size_);
    done_.swap(building_);
    donePicture_ = picture_;
    ++stats_.frames;
    stats_.bytes += u32(size_);
    stats_.lastMs = nowMs - startedMs_;
    return true;
}

bool FrameReceiver::next(u32 nowMs, u8* out, usize capacity, usize* size)
{
    if (!any_ || capacity < kNeedHeader + usize(kMaxAsked)) {
        return false;
    }
    if (sayGot_) {
        sayGot_ = false;
        out[0] = kGot;
        putNumber(out + 1, number_);
        *size = kGotSize;
        return true;
    }
    if (whole_ || u32(nowMs - heardMs_) < kAskAfterMs) {
        return false;
    }
    int asked = 0;
    for (int i = 0; i < parts_ && asked < kMaxAsked; ++i) {
        if (!has(i)) {
            out[kNeedHeader + usize(asked++)] = u8(i);
        }
    }
    out[0] = kNeed;
    putNumber(out + 1, number_);
    out[3] = u8(asked);
    *size = kNeedHeader + usize(asked);
    heardMs_ = nowMs;  // not again before it had time to answer
    return true;
}

}  // namespace mc::net::pad
