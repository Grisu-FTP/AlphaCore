// Consoles used as controllers. See pad_link.hpp.

#include "core/net/pad_link.hpp"

#include "core/net/local_beacon.hpp"
#include "core/net/wire.hpp"

#include <cstring>

namespace mc::net::pad {

namespace {

// On `link::Msg`'s numbers, past the ones a session uses.
enum class Kind : u8 {
    Hello = 40,
    Welcome = 41,
    Reject = 42,
    State = 43,
    Style = 44,
    Input = 45,
    Away = 46,
    Bye = 47,
    ClosePairing = 48,
};

constexpr link::Msg msg(Kind kind)
{
    return link::Msg(u8(kind));
}

constexpr usize kMaxName = 32;
constexpr usize kMaxReason = 120;
constexpr usize kMaxVersion = 32;
constexpr usize kMaxPack = 200;
// Model and player, and the two colours.
constexpr usize kSeatBytes = 2 + 2 * 3;
constexpr u8 kMenuUpBit = 1, kPairingBit = 2;
constexpr usize kSampleBytes = 4 + 4 * 2 + 1 + 2 * 2;

// A length byte and the text, which came off the air.
void putText(std::string_view text, usize limit, std::vector<u8>* out)
{
    const std::string_view cut = clipUtf8(text, limit);
    out->push_back(u8(cut.size()));
    out->insert(out->end(), cut.begin(), cut.end());
}

bool getText(ByteReader* in, usize limit, std::string* out)
{
    u8 length = 0;
    const u8* bytes = nullptr;
    if (!in->getU8(&length) || length > limit || !in->getBytes(length, &bytes)) {
        return false;
    }
    out->assign(reinterpret_cast<const char*>(bytes), length);
    return true;
}

bool styleOf(u8 raw, Style* out)
{
    if (raw >= kStyleCount) {
        return false;
    }
    *out = Style(raw);
    return true;
}

bool newer(u16 a, u16 b)
{
    return i16(u16(a - b)) > 0;
}

}  // namespace

const char* styleName(Style style)
{
    switch (style) {
    case Style::DualScreen:   return "Dual Screen";
    case Style::MirrorScreen: return "Mirror Screen";
    case Style::GamepadOnly:  return "Gamepad Only";
    }
    return "?";
}

Style nextStyle(Style from, u8 styles)
{
    for (int step = 1; step < kStyleCount; ++step) {
        const Style style = Style((int(from) + step) % kStyleCount);
        if ((styles & styleBit(style)) != 0) {
            return style;
        }
    }
    return from;
}

// ---------------------------------------------------------------------------
// Bodies

void encode(const Hello& value, std::vector<u8>* out)
{
    out->clear();
    ByteWriter w(out);
    w.putI16(i16(value.protocol));
    w.putBytes(value.token, kTokenBytes);
    w.putI16(i16(value.attempt));
    w.putU8(u8(value.model));
    w.putI32(i32(value.colour[0]));
    w.putI32(i32(value.colour[1]));
    w.putU8(value.distance);
    putText(value.name, kMaxName, out);
    putText(value.version, kMaxVersion, out);
}

bool decode(const u8* body, usize size, Hello* out)
{
    ByteReader in(body, size);
    i16 protocol = 0;
    if (!in.getI16(&protocol)) {
        return false;
    }
    out->protocol = u16(protocol);
    if (out->protocol != kProtocol) {
        return true;  // the rest is another build's business; it is refused
    }
    const u8* token = nullptr;
    u8 model = 0;
    i16 attempt = 0;
    i32 left = 0, right = 0;
    if (!in.getBytes(kTokenBytes, &token) || !in.getI16(&attempt) || !in.getU8(&model) || !in.getI32(&left)
        || !in.getI32(&right) || !in.getU8(&out->distance) || !getText(&in, kMaxName, &out->name)
        || !getText(&in, kMaxVersion, &out->version)) {
        return false;
    }
    std::memcpy(out->token, token, kTokenBytes);
    out->attempt = u16(attempt);
    out->model = model == u8(Model::Switch2) ? Model::Switch2 : Model::Switch1;
    out->colour[0] = u32(left) & 0xFFFFFFu;
    out->colour[1] = u32(right) & 0xFFFFFFu;
    return true;
}

void encode(const State& value, std::vector<u8>* out)
{
    out->clear();
    out->push_back(u8(value.player));
    out->push_back(u8(value.style));
    out->push_back(u8((value.menuUp ? kMenuUpBit : 0) | (value.pairing ? kPairingBit : 0)));
    out->push_back(value.styles);
    out->push_back(u8(value.screen >> 8));
    out->push_back(u8(value.screen));
    out->push_back(value.world);
    out->push_back(value.distance);
    putText(value.pack, kMaxPack, out);
    out->push_back(value.seat);
    u8 here = 0;
    for (int i = 0; i < kMaxPads; ++i) {
        here |= value.seats[i].here ? u8(1u << i) : u8(0);
    }
    out->push_back(here);
    for (const Seat& seat : value.seats) {
        if (!seat.here) {
            continue;
        }
        out->push_back(u8(seat.model));
        out->push_back(u8(seat.player));
        for (const u32 colour : seat.colour) {
            out->push_back(u8(colour >> 16));
            out->push_back(u8(colour >> 8));
            out->push_back(u8(colour));
        }
    }
}

bool decode(const u8* body, usize size, State* out)
{
    Style style;
    if (size < 8 || !styleOf(body[1], &style)) {
        return false;
    }
    ByteReader rest(body + 8, size - 8);
    u8 here = 0;
    if (!getText(&rest, kMaxPack, &out->pack) || !rest.getU8(&out->seat)
        || out->seat >= kMaxPads || !rest.getU8(&here) || (here >> kMaxPads) != 0) {
        return false;
    }
    for (int i = 0; i < kMaxPads; ++i) {
        Seat seat;
        seat.here = (here >> i & 1) != 0;
        const u8* bytes = nullptr;
        if (seat.here) {
            if (!rest.getBytes(kSeatBytes, &bytes)) {
                return false;
            }
            seat.model = bytes[0] == u8(Model::Switch2) ? Model::Switch2 : Model::Switch1;
            seat.player = i8(bytes[1]);
            for (int c = 0; c < 2; ++c) {
                const u8* rgb = bytes + 2 + c * 3;
                seat.colour[c] = u32(rgb[0]) << 16 | u32(rgb[1]) << 8 | rgb[2];
            }
        }
        out->seats[i] = seat;
    }
    out->screen = u16(u16(body[4]) << 8 | body[5]);
    out->world = body[6];
    out->distance = body[7];
    out->player = i8(body[0]);
    out->style = style;
    out->menuUp = (body[2] & kMenuUpBit) != 0;
    out->pairing = (body[2] & kPairingBit) != 0;
    out->styles = u8(body[3] & ((1u << kStyleCount) - 1u));
    return true;
}

void encodeInput(u16 newest, const Input* samples, int count, std::vector<u8>* out)
{
    out->clear();
    ByteWriter w(out);
    w.putI16(i16(newest));
    w.putU8(u8(count));
    for (int i = 0; i < count; ++i) {
        const Input& s = samples[i];
        w.putI32(i32(s.buttons));
        w.putI16(s.leftX);
        w.putI16(s.leftY);
        w.putI16(s.rightX);
        w.putI16(s.rightY);
        w.putU8(s.touched ? 1 : 0);
        w.putI16(i16(s.touchX));
        w.putI16(i16(s.touchY));
    }
}

bool decodeInput(const u8* body, usize size, u16* newest, Input* samples, int* count)
{
    ByteReader in(body, size);
    i16 number = 0;
    u8 held = 0;
    if (!in.getI16(&number) || !in.getU8(&held) || held == 0 || held > kInputHistory
        || in.remaining() < usize(held) * kSampleBytes) {
        return false;
    }
    for (int i = 0; i < int(held); ++i) {
        Input& s = samples[i];
        i32 buttons = 0;
        u8 touched = 0;
        i16 x = 0, y = 0;
        if (!in.getI32(&buttons) || !in.getI16(&s.leftX) || !in.getI16(&s.leftY)
            || !in.getI16(&s.rightX) || !in.getI16(&s.rightY) || !in.getU8(&touched)
            || !in.getI16(&x) || !in.getI16(&y)) {
            return false;
        }
        s.buttons = u32(buttons);
        s.touched = touched != 0;
        s.touchX = u16(x);
        s.touchY = u16(y);
    }
    *newest = u16(number);
    *count = int(held);
    return true;
}

// ---------------------------------------------------------------------------
// InputFold

void InputFold::reset()
{
    *this = InputFold{};
}

void InputFold::add(u16 newest, const Input* samples, int count, u32 nowMs)
{
    for (int i = 0; i < count; ++i) {
        const u16 number = u16(newest - (count - 1 - i));
        if (any_ && !newer(number, seen_)) {
            continue;
        }
        const Input& s = samples[i];
        pressed_ |= s.buttons & ~last_.buttons;
        if (s.touched && !last_.touched) {
            tapped_ = true;
            tapX_ = s.touchX;
            tapY_ = s.touchY;
        }
        last_ = s;
        seen_ = number;
        any_ = true;
        heardMs_ = nowMs;
    }
}

InputFold::Frame InputFold::take(u32 nowMs)
{
    if (any_ && u32(nowMs - heardMs_) > kInputTimeoutMs) {
        last_ = Input{};
        pressed_ = 0;
        tapped_ = false;
    }
    Frame out;
    out.hold = last_.buttons | pressed_;
    out.trigger = pressed_ | (out.hold & ~held_);
    out.release = held_ & ~out.hold;
    out.now = last_;
    if (tapped_ && touchTold_) {
        out.now.touched = false;  // the lift first; the landing is the next frame's
    } else if (tapped_) {
        out.now.touched = true;
        out.now.touchX = tapX_;
        out.now.touchY = tapY_;
        tapped_ = false;
    }
    touchTold_ = out.now.touched;
    held_ = out.hold;
    pressed_ = 0;
    return out;
}

// ---------------------------------------------------------------------------
// PadHost

namespace {

// What a message was about, for a sink that is a plain function.
struct Heard {
    PadHost* host;
    int pad;
};

}  // namespace

PadHost::PadHost()
{
    frame_.resize(link::kMaxDatagram);
}

void PadHost::reset()
{
    for (Pad& pad : pads_) {
        pad.phase = Phase::Free;
        pad.input.reset();
    }
    knownCount_ = 0;
    pumped_ = false;
}

int PadHost::padAt(u16 node) const
{
    for (int i = 0; i < kMaxPads; ++i) {
        if (pads_[i].phase == Phase::Here && pads_[i].node == node) {
            return i;
        }
    }
    return -1;
}

bool PadHost::remembered(const u8* token) const
{
    for (int i = 0; i < knownCount_; ++i) {
        if (std::memcmp(known_[i], token, kTokenBytes) == 0) {
            return true;
        }
    }
    return false;
}

void PadHost::remember(const u8* token)
{
    forget(token);
    if (knownCount_ == kRemembered) {
        std::memmove(known_[0], known_[1], (kRemembered - 1) * kTokenBytes);
        --knownCount_;
    }
    std::memcpy(known_[knownCount_++], token, kTokenBytes);
}

void PadHost::forget(const u8* token)
{
    for (int i = 0; i < knownCount_; ++i) {
        if (std::memcmp(known_[i], token, kTokenBytes) == 0) {
            --knownCount_;
            std::memmove(known_[i], known_[i + 1], usize(knownCount_ - i) * kTokenBytes);
            return;
        }
    }
}

void PadHost::onDoor(void* ctx, link::Msg kind, const u8* body, usize size)
{
    Door* door = static_cast<Door*>(ctx);
    if (kind == msg(Kind::Hello) && decode(body, size, &door->hello)) {
        door->asked = true;
    }
}

void PadHost::onMessage(void* ctx, link::Msg kind, const u8* body, usize size)
{
    const Heard* heard = static_cast<const Heard*>(ctx);
    PadHost& self = *heard->host;
    Pad& pad = self.pads_[heard->pad];
    switch (Kind(u8(kind))) {
    case Kind::Input: {
        u16 newest = 0;
        Input samples[kInputHistory];
        int count = 0;
        if (decodeInput(body, size, &newest, samples, &count)) {
            pad.input.add(newest, samples, count, self.nowMs_);
        }
        break;
    }
    case Kind::Style: {
        Style style;
        if (size >= 1 && styleOf(body[0], &style)) {
            self.setStyle(heard->pad, style);
        }
        break;
    }
    case Kind::ClosePairing:
        self.closeAsked_ = self.open_;
        break;
    case Kind::Bye:
        pad.leaving = true;
        break;
    default:
        break;
    }
}

// **Unacknowledged, and without acknowledging what it answers**: nothing is kept
// that could send it again, so it has to be the other end that asks again.
void PadHost::refuse(u16 node, bool lost, const char* why, u32 nowMs, link::Datagrams& datagrams)
{
    body_.clear();
    body_.push_back(lost ? 1 : 0);
    putText(why, kMaxReason, &body_);
    door_.reset(nowMs);
    door_.queue(msg(Kind::Reject), body_, false);
    door_.flush(nowMs, datagrams, node);
}

// Somebody who is not in yet. Their Hello comes again until it is answered.
void PadHost::arrive(u16 node, const u8* data, usize size, u32 nowMs, link::Datagrams& datagrams)
{
    Door door;
    door_.reset(nowMs);
    if (!door_.receive(data, size, nowMs, &PadHost::onDoor, &door)) {
        return;
    }
    if (!door.asked) {
        // One this end has given up on, or sent away, and that has not heard.
        refuse(node, true, "The connection was lost.", nowMs, datagrams);
        return;
    }
    if (door.hello.protocol != kProtocol || door.hello.version != version_) {
        refuse(node, false, "The consoles run different versions of the game.", nowMs, datagrams);
        return;
    }
    // Its old place, whether the host has noticed it left or not.
    int at = -1;
    for (int i = 0; i < kMaxPads; ++i) {
        if (pads_[i].phase != Phase::Free
            && std::memcmp(pads_[i].hello.token, door.hello.token, kTokenBytes) == 0) {
            at = i;
        }
    }
    if (at < 0 && !open_ && !remembered(door.hello.token)) {
        refuse(node, false, "Open Pair Switch Consoles on the other console.", nowMs, datagrams);
        return;
    }
    // Then one nobody has had, and only then one that may yet be missed.
    for (const Phase wanted : {Phase::Free, Phase::Lost}) {
        for (int i = 0; i < kMaxPads && at < 0; ++i) {
            if (pads_[i].phase == wanted
                && (wanted == Phase::Free || u32(nowMs - pads_[i].lostMs) >= kReturnMs)) {
                at = i;
            }
        }
    }
    if (at < 0) {
        refuse(node, false, "Four consoles are connected already.", nowMs, datagrams);
        return;
    }

    Pad& pad = pads_[at];
    const bool back = pad.phase != Phase::Free
                      && std::memcmp(pad.hello.token, door.hello.token, kTokenBytes) == 0;
    Style style = back ? pad.state.style : Style::DualScreen;
    if ((styles_ & styleBit(style)) == 0) {
        style = nextStyle(style, styles_);
    }
    pad.phase = Phase::Here;
    pad.node = node;
    pad.heardMs = nowMs;
    pad.leaving = false;
    ++pad.arrivals;
    pad.hello = std::move(door.hello);
    pad.state = State{};
    pad.state.style = style;
    pad.state.styles = styles_;
    pad.tell = true;
    pad.input.reset();
    pad.peer.reset(nowMs);
    Heard heard{this, at};
    pad.peer.receive(data, size, nowMs, &PadHost::onMessage, &heard);
    body_.clear();
    pad.peer.queue(msg(Kind::Welcome), body_, true);
    remember(pad.hello.token);
}

bool PadHost::startsOver(int pad, const u8* data, usize size, u32 nowMs)
{
    // A Hello is the first thing sent reliably, and so number zero.
    if (size < link::kHeaderSize || data[1] != 0 || data[2] != 0) {
        return false;
    }
    Door door;
    door_.reset(nowMs);
    door_.receive(data, size, nowMs, &PadHost::onDoor, &door);
    const Hello& had = pads_[pad].hello;
    return door.asked
           && (door.hello.attempt != had.attempt
               || std::memcmp(door.hello.token, had.token, kTokenBytes) != 0);
}

void PadHost::lose(Pad& pad, u32 nowMs)
{
    pad.phase = Phase::Lost;
    pad.lostMs = nowMs;
    pad.input.reset();
}

// Everybody is told of everybody.
void PadHost::seatEverybody()
{
    Seat seats[kMaxPads];
    for (int i = 0; i < kMaxPads; ++i) {
        if (pads_[i].phase == Phase::Here && !pads_[i].leaving) {
            const Hello& hello = pads_[i].hello;
            seats[i] = {true, hello.model, pads_[i].state.player,
                        {hello.colour[0], hello.colour[1]}};
        }
    }
    for (int i = 0; i < kMaxPads; ++i) {
        State& state = pads_[i].state;
        state.pairing = open_;
        state.seat = u8(i);
        for (int k = 0; k < kMaxPads; ++k) {
            state.seats[k] = seats[k];
        }
    }
}

void PadHost::pump(u32 nowMs, link::Datagrams& datagrams)
{
    nowMs_ = nowMs;
    // **A console that stood still hears from nobody**: the gap is its own --
    // a world being opened or saved -- and is not held against the gamepads.
    const u32 gap = pumped_ ? u32(nowMs - lastPumpMs_) : 0;
    if (gap >= link::kStallMs) {
        for (Pad& pad : pads_) {
            pad.heardMs += gap;
            pad.lostMs += gap;
            if (pad.phase == Phase::Here) {
                pad.peer.forgive(gap);
            }
        }
    }
    lastPumpMs_ = nowMs;
    pumped_ = true;

    usize size = 0;
    u16 node = 0;
    while (datagrams.receive(frame_.data(), frame_.size(), &size, &node)) {
        int at = padAt(node);
        if (at >= 0 && startsOver(at, frame_.data(), size, nowMs)) {
            lose(pads_[at], nowMs);
            at = -1;
        }
        if (at < 0) {
            arrive(node, frame_.data(), size, nowMs, datagrams);
            continue;
        }
        Heard heard{this, at};
        if (pads_[at].peer.receive(frame_.data(), size, nowMs, &PadHost::onMessage, &heard)) {
            pads_[at].heardMs = nowMs;
        }
    }

    seatEverybody();
    for (Pad& pad : pads_) {
        if (pad.phase == Phase::Lost && u32(nowMs - pad.lostMs) >= kReturnMs) {
            pad.phase = Phase::Free;
        }
        if (pad.phase != Phase::Here) {
            continue;
        }
        if (pad.leaving) {
            pad.peer.flush(nowMs, datagrams, pad.node);  // the acknowledgement
            pad.phase = Phase::Free;
            pad.input.reset();
            continue;
        }
        if (pad.tell || !(pad.state == pad.told)) {
            encode(pad.state, &body_);
            if (pad.peer.queue(msg(Kind::State), body_, true)) {
                pad.told = pad.state;
                pad.tell = false;
            }
        }
        if (!pad.peer.flush(nowMs, datagrams, pad.node)
            || u32(nowMs - pad.heardMs) >= kPadSilenceMs) {
            lose(pad, nowMs);
        }
    }
}

void PadHost::announceAway(u32 nowMs, u32 ms, link::Datagrams& datagrams)
{
    body_.clear();
    const u32 asked = ms > link::kMaxAwayMs ? link::kMaxAwayMs : ms;
    body_.push_back(u8(asked >> 8));
    body_.push_back(u8(asked));
    for (Pad& pad : pads_) {
        if (pad.phase == Phase::Here) {
            pad.peer.queue(msg(Kind::Away), body_, true);
            pad.peer.flush(nowMs, datagrams, pad.node);
        }
    }
}

void PadHost::dismiss(int index, const char* why, u32 nowMs, link::Datagrams& datagrams)
{
    if (!valid(index) || pads_[index].phase == Phase::Free) {
        return;
    }
    Pad& pad = pads_[index];
    if (pad.phase == Phase::Here) {
        body_.clear();
        putText(why, kMaxReason, &body_);
        pad.peer.queue(msg(Kind::Bye), body_, true);
        pad.peer.flush(nowMs, datagrams, pad.node);
    }
    forget(pad.hello.token);
    pad.phase = Phase::Free;
    pad.input.reset();
}

void PadHost::dismissAll(const char* why, u32 nowMs, link::Datagrams& datagrams)
{
    for (int i = 0; i < kMaxPads; ++i) {
        dismiss(i, why, nowMs, datagrams);
    }
}

int PadHost::connectedCount() const
{
    int count = 0;
    for (const Pad& pad : pads_) {
        count += pad.phase == Phase::Here ? 1 : 0;
    }
    return count;
}

bool PadHost::needed(u32 nowMs) const
{
    for (const Pad& pad : pads_) {
        if (pad.phase == Phase::Here
            || (pad.phase == Phase::Lost && u32(nowMs - pad.lostMs) < kReturnMs)) {
            return true;
        }
    }
    return false;
}

void PadHost::setStyle(int pad, Style style)
{
    if (valid(pad) && (pads_[pad].state.styles & styleBit(style)) != 0) {
        pads_[pad].state.style = style;
    }
}

void PadHost::cycleStyle(int pad)
{
    if (valid(pad)) {
        pads_[pad].state.style = nextStyle(pads_[pad].state.style, pads_[pad].state.styles);
    }
}

void PadHost::setPlace(int pad, int player, bool menuUp)
{
    if (valid(pad)) {
        pads_[pad].state.player = i8(player);
        pads_[pad].state.menuUp = menuUp;
    }
}

void PadHost::setScreen(int pad, u16 screen, u8 world, u8 distance, const std::string& pack)
{
    if (valid(pad)) {
        State& state = pads_[pad].state;
        state.screen = screen;
        state.world = world;
        state.distance = distance;
        if (state.pack != pack) {
            state.pack = pack;
        }
    }
}

InputFold::Frame PadHost::takeInput(int pad, u32 nowMs)
{
    return connected(pad) ? pads_[pad].input.take(nowMs) : InputFold::Frame{};
}

// ---------------------------------------------------------------------------
// PadClient

PadClient::PadClient() = default;

void PadClient::start(u16 node, const Hello& hello, u32 nowMs)
{
    node_ = node;
    phase_ = Phase::Joining;
    startedMs_ = nowMs;
    lastPumpMs_ = nowMs;
    nowMs_ = nowMs;
    state_ = State{};
    reason_.clear();
    lost_ = false;
    historyCount_ = 0;
    newest_ = 0;
    styleWanted_ = false;
    closeWanted_ = false;
    peer_.reset(nowMs);
    Hello mine = hello;
    mine.attempt = ++attempt_;
    encode(mine, &body_);
    peer_.queue(msg(Kind::Hello), body_, true);
}

void PadClient::setInput(const Input& input)
{
    if (historyCount_ == kInputHistory) {
        for (int i = 1; i < kInputHistory; ++i) {
            history_[i - 1] = history_[i];
        }
        --historyCount_;
    }
    history_[historyCount_++] = input;
    ++newest_;
}

void PadClient::requestStyle(Style style)
{
    styleWanted_ = true;
    wanted_ = style;
}

void PadClient::end(std::string reason, bool lost)
{
    if (phase_ != Phase::Ended) {
        phase_ = Phase::Ended;
        reason_ = std::move(reason);
        lost_ = lost;
    }
}

void PadClient::drop(const char* why)
{
    if (phase_ == Phase::Joining || phase_ == Phase::Here) {
        end(why);
    }
}

void PadClient::onMessage(void* ctx, link::Msg kind, const u8* body, usize size)
{
    PadClient& self = *static_cast<PadClient*>(ctx);
    switch (Kind(u8(kind))) {
    case Kind::Welcome:
        if (self.phase_ == Phase::Joining) {
            self.phase_ = Phase::Here;
        }
        break;
    case Kind::State: {
        State state;
        if (decode(body, size, &state)) {
            self.state_ = state;
        }
        break;
    }
    case Kind::Away:
        if (size >= 2) {
            self.peer_.grantAway(self.nowMs_, u32(body[0]) << 8 | body[1]);
        }
        break;
    case Kind::Reject:
    case Kind::Bye: {
        ByteReader in(body, size);
        u8 lost = 0;
        std::string why;
        if (Kind(u8(kind)) == Kind::Reject) {
            in.getU8(&lost);
        }
        if (!getText(&in, kMaxReason, &why) || why.empty()) {
            why = "The other console ended the connection.";
        }
        self.end(std::move(why), lost != 0);
        break;
    }
    default:
        break;
    }
}

void PadClient::receive(const u8* data, usize size, u32 nowMs)
{
    if (phase_ != Phase::Joining && phase_ != Phase::Here) {
        return;
    }
    nowMs_ = nowMs;
    peer_.receive(data, size, nowMs, &PadClient::onMessage, this);
}

void PadClient::pump(u32 nowMs, link::Datagrams& datagrams)
{
    if (phase_ != Phase::Joining && phase_ != Phase::Here) {
        return;
    }
    const u32 gap = nowMs - lastPumpMs_;
    if (gap >= link::kStallMs) {
        peer_.forgive(gap);
        startedMs_ += gap;
    }
    lastPumpMs_ = nowMs;
    if (phase_ == Phase::Joining && u32(nowMs - startedMs_) >= kJoinMs) {
        end("The other console did not answer.");
        return;
    }
    if (peer_.timedOut(nowMs)) {
        end("The connection was lost.", true);
        return;
    }
    if (phase_ == Phase::Here) {
        if (styleWanted_) {
            const u8 style = u8(wanted_);
            styleWanted_ = !peer_.queue(msg(Kind::Style), &style, 1, true);
        }
        if (closeWanted_) {
            closeWanted_ = !peer_.queue(msg(Kind::ClosePairing), nullptr, 0, true);
        }
        if (historyCount_ > 0) {
            encodeInput(newest_, history_, historyCount_, &body_);
            peer_.queue(msg(Kind::Input), body_, false);
        }
    }
    if (!peer_.flush(nowMs, datagrams, node_)) {
        end("The connection was lost.", true);
    }
}

void PadClient::leave(u32 nowMs, link::Datagrams& datagrams)
{
    if (phase_ == Phase::Joining || phase_ == Phase::Here) {
        body_.clear();
        peer_.queue(msg(Kind::Bye), body_, true);
        peer_.flush(nowMs, datagrams, node_);
    }
    phase_ = Phase::Idle;
}

}  // namespace mc::net::pad
