#pragma once

// The other console's end of a session: everything a guest owns, from the link
// up to the stream `NetPlay` plays out of.
//
// **The link is the platform's.** A guest arrives over the internet (the link
// `Online` holds) or over a platform's local wireless (the 3DS's UDS, joined
// from a scan); either way the platform brings it up and hands it to
// `joinOnline`. Everything above the link is the same -- the same Hello, the
// same Welcome, the same terrain made for the host.
//
// **One object for two screens.** A guest's life has two halves -- the lobby,
// where it is connected and the host has not started sending a world, and the
// game, where it has -- and they used to be two places holding the same three
// objects. They are one object now because the link does not restart in
// between: the session that answered the Hello is the session that carries the
// columns, and dropping it to enter the game would mean joining twice.
//
// The line between them is `ready()`: the host's Login has arrived, which is
// the moment there is a world to be in. Until then `pumpLobby` reads the radio
// and makes terrain for the host; afterwards `pump` moves bytes between the
// radio and `core/net/local_channel.hpp` and the game does the rest.
//
// **What a guest still does for the host while playing.** It answers terrain
// requests, but far more slowly than in the lobby -- a console with a world to
// draw is a player, not a render farm. See `kPlayingTerrainMs`.

#include "core/net/local_channel.hpp"
#include "core/net/session.hpp"
#include "core/net/terrain_share.hpp"
#include "core/settings/world_settings.hpp"
#include "core/util/types.hpp"
#include "core/play/player_profile.hpp"
#include "core/play/session_link.hpp"

#include <memory>

#include <string>
#include <vector>

namespace mc::play {

class GuestPlay : public net::link::SessionListener {
public:
    GuestPlay();
    ~GuestPlay() override;

    GuestPlay(const GuestPlay&) = delete;
    GuestPlay& operator=(const GuestPlay&) = delete;

    // **Joins a host over a link that is already up**: one the rendezvous server
    // introduced (two consoles talking directly or through a relay, see
    // core/play/online.hpp) or a platform's local-wireless link. There is
    // nothing to start and nothing that can fail here.
    void joinOnline(SessionLink& link, const std::string& name);

    // The lobby's frame: read the link, answer whatever terrain the host has
    // asked for, and note what happened. True when something changed that the
    // screen should be redrawn for.
    bool pumpLobby();

    // The game's frame: the link in, the channel's outbox out. Called at the
    // top of the loop, before `NetPlay::pump` reads what arrived.
    void pump();

    // **The host has sent a Login**, so there is a world coming and the game
    // can start. Until this is true there is nothing to draw.
    bool ready() const;

    // Leaves on purpose, telling the host first. Safe to call twice.
    void leave(const std::string& reason);

    // The session ended without this end asking -- the host quit, or the link
    // went quiet. `reason` says which.
    bool finished() const;

    net::PacketChannel& channel() { return channel_; }

    // ---- The extra players on this console ---------------------------------
    //
    // **Each is another guest to the host**, over this console's one link. See
    // `net::link::SeatJoin` and `HostPlay::addSeat`, which is the host's half.

    // False when the host's build does not know of them.
    bool seatsOffered() const { return session_.seatsOffered(); }
    // **What this console calls itself for its guests' saves** (`userTag`), the same
    // however the world is opened: `name` changes with the login. Before the first
    // `addSeat`; without it that name is used.
    void setConsoleName(const std::string& name) { consoleName_ = name; }
    // Asks for one. Their number here, or -1 when there is no room on this end. The
    // host's answer comes over their stream: a Login, or the end of it with why.
    int addSeat(const std::string& name, const UserRef& who);
    // Their stream, until `removeSeat`; closed when the host or the link ends it.
    net::PacketChannel* seatChannel(int seat);
    void removeSeat(int seat);

    net::link::GuestSession::State state() const { return session_.state(); }
    const std::string& reason() const { return session_.reason(); }
    const std::string& worldName() const { return session_.worldName(); }
    const std::string& hostName() const { return session_.hostName(); }
    int playerCount() const { return int(session_.players().size()); }
    // The first player of every console here, for `net::RemoteEntities::sessionNames`.
    void names(net::NameList* out) const;
    u32 rttMs() const { return session_.rttMs(); }
    u32 terrainAnswered() const { return responder_.answered(); }
    bool active() const { return link_ != nullptr && link_->active(); }

    // **How the host's world is played**, which this console adopts rather than
    // choosing for itself: a guest in a Survival world must not be flying and a
    // guest in a Creative one must not be starving. Known from the Welcome, and
    // updated whenever the host changes it -- the pause menu can turn a world
    // Creative without anybody leaving it.
    settings::Gamemode gamemode() const { return gamemode_; }
    settings::Difficulty difficulty() const { return difficulty_; }

    // True once, each time the host has changed them. The game loop asks each
    // frame and applies what it finds.
    bool takeRulesChange();

    // What the session has reported, as lines for the lobby to draw.
    const std::vector<std::string>& lines() const { return lines_; }
    void clearLines() { lines_.clear(); }

    // **The console is about to stop running** -- the HOME menu, or the system
    // keyboard. The host is told before it happens, so it waits rather than
    // timing this console out. 3DAlpha hooks every applet in the build for
    // this; here `App` calls it from its ProcUI handling.
    void announceAway(u32 expectedMs);

private:
    void onPlayerJoined(u8 playerId, const std::string& name) override;
    void onPlayerLeft(u8 playerId, const std::string& reason) override;
    void onChat(u8 playerId, const std::string& text) override;
    void onTerrainRequest(const u8* body, usize size) override;
    void onWorldRules(const net::link::WorldRules& rules) override;
    void onGamePacket(u8 playerId, const u8* data, usize size) override;
    void onSeatAnswer(const net::link::SeatAnswer& answer) override;
    void onSeatLeave(u8 playerId, const net::link::SeatLeave& leave) override;
    void onSeatPacket(u8 playerId, u8 seat, u8 serial, const u8* data, usize size) override;

    struct Seat {
        std::unique_ptr<net::LocalChannel> channel;  // null is a free one
        net::link::SeatJoin join;
        bool askOwed = false;   // the window had no room for the question
        bool answered = false;  // the host let them in: their stream has begun
        bool leaveOwed = false;  // ...or for the goodbye of who was here before
        net::link::SeatLeave leave;
        std::vector<u8> outbound;
    };
    void pumpSeats();
    const net::BesideList& beside();  // who plays here beside the first
    void endSeats(const std::string& reason);

    // One column for the host, if it has asked for one and this end is willing
    // to spend the time now. True when one was made and sent.
    bool answerTerrain();

    // Whatever the channel has encoded, onto the link, in pieces the link can
    // carry. What it will not take stays for the next frame.
    void flushChannel();

    void add(std::string line);

    // The link the rendezvous server introduced, and the thing every line
    // below talks through. Borrowed: `Online` owns it.
    SessionLink* link_ = nullptr;
    net::link::GuestSession session_;
    net::link::TerrainResponder responder_;
    net::LocalChannel channel_;
    std::vector<std::string> lines_;
    std::vector<u8> outbound_;
    Seat seats_[net::link::kMaxSeats];
    net::BesideList beside_;  // `beside`'s, reused
    u8 seatSerial_ = 0;
    std::string name_;
    std::string consoleName_;  // see `setConsoleName`
    settings::Gamemode gamemode_ = settings::Gamemode::Survival;
    settings::Difficulty difficulty_ = settings::Difficulty::Normal;
    bool rulesChanged_ = false;
    bool channelStarted_ = false;
    bool left_ = false;
    u32 terrainAtMs_ = 0;
};

}  // namespace mc::play
