// A guest's end of a session. See guest_play.hpp.

#include "core/play/guest_play.hpp"

#include "core/util/clock.hpp"

#include <algorithm>
#include <cstring>

namespace mc::play {

namespace {

// How much of the channel's outbox goes onto the link in one message. Under
// `net::link::kMaxMessage` (1,388) with room to spare; the link refuses
// anything longer outright.
constexpr usize kLinkChunk = 1024;

// How often a guest that is *playing* makes a column for the host. In the
// lobby it is one a frame -- there is nothing else for the console to do -- and
// in a world it is this, because the generation is a millisecond and a half
// and the player it belongs to would rather have the frame.
constexpr u32 kPlayingTerrainMs = 500;

// The most the lobby keeps on screen.
constexpr usize kMaxLines = 5;

u32 nowMs()
{
    return monotonicMillis32();
}

}  // namespace

GuestPlay::GuestPlay() = default;

GuestPlay::~GuestPlay()
{
    leave("left the session");
}

// **Nothing to start and nothing that can fail.** By the time this is called
// the punch has already landed, the relay has been allocated or the radio has
// joined the beacon; what is handed over is a link that is up. The Hello that
// follows is the same over every link, which is what lets any of the consoles
// join any other.
void GuestPlay::joinOnline(SessionLink& link, const std::string& name)
{
    link_ = &link;
    name_ = name;
    left_ = false;
    lines_.clear();

    net::link::GeneratorId own;
    own.version = net::link::generatorVersion();
    session_.join(name, own, nowMs(), this);
}

void GuestPlay::announceAway(u32 expectedMs)
{
    if (link_ != nullptr && link_->active()) {
        session_.announceAway(expectedMs, nowMs(), *link_);
    }
}

void GuestPlay::leave(const std::string& reason)
{
    if (left_) {
        return;
    }
    left_ = true;
    if (link_ != nullptr && link_->active()) {
        session_.leave(reason, nowMs(), *link_);
    }
    // **The channel before the link**, because stopping it joins a thread that
    // may be halfway through a column and the link's buffers are what it reads
    // out of.
    channel_.stop();
    endSeats(reason);
    if (link_ != nullptr) {
        link_->leave();
        link_ = nullptr;
    }
}

bool GuestPlay::ready() const
{
    return channel_.state() == net::PacketChannel::State::Playing;
}

bool GuestPlay::finished() const
{
    return session_.state() == net::link::GuestSession::State::Finished;
}

void GuestPlay::add(std::string line)
{
    lines_.push_back(std::move(line));
    if (lines_.size() > kMaxLines) {
        lines_.erase(lines_.begin());
    }
}

void GuestPlay::onPlayerJoined(u8 playerId, const std::string& name)
{
    (void)playerId;
    net::NameList all;
    names(&all);
    add(std::string(all.shown(name)) + " joined");
}

void GuestPlay::names(net::NameList* out) const
{
    out->clear();
    for (const net::link::Player& player : session_.players()) {
        out->add(player.name);
    }
}

void GuestPlay::onPlayerLeft(u8 playerId, const std::string& reason)
{
    (void)playerId;
    add(reason.empty() ? std::string("somebody left") : "somebody left: " + reason);
}

void GuestPlay::onChat(u8 playerId, const std::string& text)
{
    (void)playerId;
    add(text);
}

void GuestPlay::onWorldRules(const net::link::WorldRules& rules)
{
    // Numbers on the wire, because core/net/ has no opinion about settings.
    // Anything the two builds do not agree on falls back to the first value,
    // which is the same rule a settings file with a bad key gets.
    const auto mode = rules.gamemode <= u8(settings::Gamemode::Creative)
                          ? settings::Gamemode(rules.gamemode)
                          : settings::Gamemode::Spectator;
    const auto hard = rules.difficulty <= u8(settings::Difficulty::Hard)
                          ? settings::Difficulty(rules.difficulty)
                          : settings::Difficulty::Peaceful;
    if (mode == gamemode_ && hard == difficulty_) {
        return;
    }
    gamemode_ = mode;
    difficulty_ = hard;
    rulesChanged_ = true;
}

bool GuestPlay::takeRulesChange()
{
    const bool changed = rulesChanged_;
    rulesChanged_ = false;
    return changed;
}

void GuestPlay::onTerrainRequest(const u8* body, usize size)
{
    responder_.onRequest(body, size);
}

void GuestPlay::onGamePacket(u8 playerId, const u8* data, usize size)
{
    (void)playerId;
    // Straight through to the parse thread. Nothing on this thread looks
    // inside it -- that is the whole point of the channel.
    channel_.feed(data, size);
}

bool GuestPlay::answerTerrain()
{
    if (!responder_.ready()) {
        if (session_.world().version != net::link::generatorVersion()) {
            return false;
        }
        responder_.open(session_.world());
    }
    std::vector<std::vector<u8>> parts;
    if (!responder_.generateOne(&parts)) {
        return false;
    }
    for (const std::vector<u8>& part : parts) {
        session_.sendTerrainPart(part.data(), part.size());
    }
    return true;
}

void GuestPlay::flushChannel()
{
    channel_.takeOutbound(&outbound_);
    usize offset = 0;
    while (offset < outbound_.size()) {
        const usize take = std::min(kLinkChunk, outbound_.size() - offset);
        if (!session_.sendGamePacket(outbound_.data() + offset, take)) {
            break;  // the window is full; the rest goes next frame
        }
        offset += take;
    }
    if (offset == outbound_.size()) {
        outbound_.clear();
    } else if (offset > 0) {
        outbound_.erase(outbound_.begin(), outbound_.begin() + std::ptrdiff_t(offset));
    }
}

// ---- the extra players -----------------------------------------------------

int GuestPlay::addSeat(const std::string& name, const UserRef& who)
{
    for (int i = 0; i < net::link::kMaxSeats; ++i) {
        Seat& seat = seats_[i];
        if (seat.channel != nullptr) {
            continue;
        }
        auto channel = std::make_unique<net::LocalChannel>();
        if (!channel->start()) {
            return -1;
        }
        seat.channel = std::move(channel);
        seat.join.seat = u8(i);
        seat.join.serial = ++seatSerial_;
        seat.join.name = name;
        userTag(who, consoleName_.empty() ? name_ : consoleName_, seat.join.who);
        seat.join.guest = who.isGuest();
        seat.askOwed = true;
        seat.answered = false;
        seat.outbound.clear();
        return i;
    }
    return -1;
}

net::PacketChannel* GuestPlay::seatChannel(int seat)
{
    return seat >= 0 && seat < net::link::kMaxSeats ? seats_[seat].channel.get() : nullptr;
}

void GuestPlay::removeSeat(int index)
{
    if (index < 0 || index >= net::link::kMaxSeats || seats_[index].channel == nullptr) {
        return;
    }
    Seat& seat = seats_[index];
    // The last of what they said, as far as the link takes it: their pack is in it.
    pumpSeats();
    if (!seat.askOwed && seat.channel->state() != net::PacketChannel::State::Closed) {
        seat.leave.seat = u8(index);
        seat.leave.serial = seat.join.serial;
        seat.leave.reason = "left the session";
        seat.leaveOwed = !session_.leaveSeat(seat.leave);
    }
    seat.channel.reset();
    seat.outbound.clear();
}

void GuestPlay::endSeats(const std::string& reason)
{
    for (Seat& seat : seats_) {
        if (seat.channel != nullptr) {
            seat.channel->closeWith("Session ended", reason);
        }
        seat.leaveOwed = false;
    }
}

const net::BesideList& GuestPlay::beside()
{
    beside_.clear();
    for (const Seat& seat : seats_) {
        // Only who the host has let in and not sent away again.
        if (seat.channel != nullptr && seat.answered
            && seat.channel->state() != net::PacketChannel::State::Closed) {
            beside_.add(seat.join.name, seat.join.guest);
        }
    }
    return beside_;
}

void GuestPlay::pumpSeats()
{
    for (int i = 0; i < net::link::kMaxSeats; ++i) {
        Seat& seat = seats_[i];
        if (seat.leaveOwed) {
            seat.leaveOwed = !session_.leaveSeat(seat.leave);
        }
        if (seat.channel == nullptr || seat.leaveOwed) {
            continue;
        }
        if (seat.askOwed) {
            seat.askOwed = !session_.joinSeat(seat.join);
            continue;
        }
        if (!seat.answered) {
            continue;
        }
        seat.channel->takeOutbound(&seat.outbound);
        usize offset = 0;
        while (offset < seat.outbound.size()) {
            const usize take = std::min(kLinkChunk, seat.outbound.size() - offset);
            if (!session_.sendSeatPacket(u8(i), seat.join.serial, seat.outbound.data() + offset,
                                         take)) {
                break;
            }
            offset += take;
        }
        seat.outbound.erase(seat.outbound.begin(),
                            seat.outbound.begin() + std::ptrdiff_t(offset));
    }
}

void GuestPlay::onSeatAnswer(const net::link::SeatAnswer& answer)
{
    Seat& seat = seats_[answer.seat];
    if (seat.channel == nullptr || seat.join.serial != answer.serial) {
        return;  // to somebody who has left again
    }
    if (answer.playerId == 0) {
        seat.channel->closeWith("Could not join", answer.reason.empty()
                                                      ? std::string("The host said no.")
                                                      : answer.reason);
        return;
    }
    seat.answered = true;
}

void GuestPlay::onSeatLeave(u8 playerId, const net::link::SeatLeave& leave)
{
    (void)playerId;
    Seat& seat = seats_[leave.seat];
    if (seat.channel != nullptr && seat.join.serial == leave.serial) {
        seat.channel->closeWith("Session ended", leave.reason);
    }
}

void GuestPlay::onSeatPacket(u8 playerId, u8 number, u8 serial, const u8* data, usize size)
{
    (void)playerId;
    Seat& seat = seats_[number];
    if (seat.channel != nullptr && seat.answered && seat.join.serial == serial) {
        seat.channel->feed(data, size);
    }
}

bool GuestPlay::pumpLobby()
{
    if (link_ == nullptr) {
        return false;
    }
    link_->service(nowMs());
    if (!link_->active()) {
        return false;
    }
    const usize before = lines_.size();
    session_.pump(nowMs(), *link_);

    if (session_.state() != net::link::GuestSession::State::Playing) {
        return lines_.size() != before;
    }

    // **The channel starts as soon as the link is up**, not when the game does.
    // The host's Login can arrive at any moment after the Welcome, and a
    // channel that was not running yet would lose the bytes in front of it --
    // the stream has no length prefixes to resynchronise on.
    if (!channelStarted_) {
        channelStarted_ = channel_.start();
    }

    // **The lobby is where a guest earns its keep.** The host is asking for
    // terrain around this console, and this console is sitting on a menu with a
    // whole core doing nothing. One column a frame: the generation is the
    // expensive call, and the link carries the answer while the next one is
    // being made.
    const bool made = answerTerrain();
    flushChannel();
    return made || lines_.size() != before;
}

void GuestPlay::pump()
{
    if (link_ == nullptr) {
        return;
    }
    // **This is the in-world pump, and `pumpLobby` is not.** Playtime starts
    // here rather than there on purpose: a guest waiting on the host's terrain
    // is sitting at a progress screen, not playing. Said before `service`, so
    // the same frame's login work sees it.
    link_->notePlaying(nowMs(), beside());
    link_->service(nowMs());
    if (!link_->active()) {
        return;
    }
    session_.pump(nowMs(), *link_);

    const u32 now = nowMs();
    if (u32(now - terrainAtMs_) >= kPlayingTerrainMs) {
        terrainAtMs_ = now;
        answerTerrain();
    }

    flushChannel();
    pumpSeats();

    if (session_.state() == net::link::GuestSession::State::Finished) {
        // The link is what knows why; the channel is what the game is watching.
        const std::string reason = session_.reason().empty()
                                       ? std::string("The host closed the world.")
                                       : session_.reason();
        channel_.closeWith("Session ended", reason);
        endSeats(reason);
    }
}

}  // namespace mc::play
