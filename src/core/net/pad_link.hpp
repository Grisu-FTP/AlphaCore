#pragma once

// **Another console as a controller.** A host lets up to four consoles in, each
// of them sends what is held on it, and hears back which player it is and what
// its screen should show.
//
// This is not a session (core/net/session.hpp): nobody joins a world, and the
// consoles need not even have one. It runs beside one on the same radio, on a
// port of its own, and shares only `link::Peer` with it.
//
//   gamepad                                host
//   -- Hello (who, what it looks like) -->
//                                       <-- Welcome, or Reject with a reason
//   -- Input, every frame --------------->
//                                       <-- State, when it changes
//   -- Style, when the button is touched ->
//   -- ClosePairing, from its own pairing screen ->
//   <-- Bye, from either end -->
//
// **Input is never resent and never lost.** Every message carries the last few
// samples, so the press in a datagram that went missing arrives with the next
// one, a frame later, instead of after a round trip.
//
// What the gamepad's own screen shows goes the other way, on a port of its own:
// core/net/pad_screen.hpp.

#include "core/net/link.hpp"
#include "core/util/types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace mc::net::pad {

// Bumped when a body below changes shape. Its own number, because a gamepad
// and a host need to agree on nothing but this file.
inline constexpr u16 kProtocol = 5;

inline constexpr int kMaxPads = 4;
// How many samples each input message repeats.
inline constexpr int kInputHistory = 8;
// Nothing heard for this long and every button is let go: a player must not
// walk on because the gamepad in somebody's bag went to sleep.
inline constexpr u32 kInputTimeoutMs = 250;
// Nothing heard for this long and the gamepad is gone. Much shorter than
// `link::kTimeoutMs`, because one that is there talks sixty times a second.
inline constexpr u32 kPadSilenceMs = 3000;
// A gamepad that was lost rather than put away has this long to come back
// before the host stops holding the radio open for it.
inline constexpr u32 kReturnMs = 5000;
// An unanswered Hello gives up after this.
inline constexpr u32 kJoinMs = 10000;
// How many consoles are remembered as welcome back while the radio is up.
inline constexpr int kRemembered = 8;

inline constexpr usize kTokenBytes = 16;

// What the gamepad's screen is for, chosen by whoever holds it.
enum class Style : u8 {
    DualScreen,    // the map, the inventory and the palette
    MirrorScreen,  // what the television shows
    GamepadOnly,   // the same, and the television no longer shows it
};
inline constexpr int kStyleCount = 3;
const char* styleName(Style style);
constexpr u8 styleBit(Style style) { return u8(1u << u8(style)); }
// The next one round of those in `styles`, or `from` where there is no other.
Style nextStyle(Style from, u8 styles);

enum class Model : u8 { Switch1, Switch2 };

// One sample of everything held. Buttons are the port's own bits; both ends are
// the same port.
struct Input {
    u32 buttons = 0;
    i16 leftX = 0, leftY = 0, rightX = 0, rightY = 0;
    bool touched = false;
    u16 touchX = 0, touchY = 0;
};

struct Hello {
    u16 protocol = kProtocol;
    // Made up once per run by the gamepad: how the host knows one that comes
    // back. Not an identity, and it says nothing about the console.
    u8 token[kTokenBytes] = {};
    // Which of its attempts this is; `PadClient::start` counts them. A console
    // that starts over is told from its old connection by it.
    u16 attempt = 0;
    Model model = Model::Switch1;
    u32 colour[2] = {0, 0};  // the left and right Joy-Con's, 0xRRGGBB or zero
    // How far it would draw the host's world, in chunks.
    u8 distance = 6;
    std::string name;
    // The game it is (`link::generatorVersion`): its blocks have to be the
    // host's.
    std::string version;
};

// One of the consoles that are in, as another of them is shown it.
struct Seat {
    bool here = false;
    Model model = Model::Switch1;
    i8 player = -1;  // as `State::player`
    u32 colour[2] = {0, 0};

    bool operator==(const Seat& o) const
    {
        return here == o.here && model == o.model && player == o.player
               && colour[0] == o.colour[0] && colour[1] == o.colour[1];
    }
};

// What the host tells a gamepad about itself.
struct State {
    i8 player = -1;  // 0 is Player 1; -1 is a controller nobody plays on
    Style style = Style::DualScreen;
    bool menuUp = false;  // a menu is on the host's screen
    u8 styles = 0;        // a `styleBit` for each the host can show

    // Which screen and which world it is being sent, 0 for none: see
    // core/net/pad_screen.hpp. And how far that world is sent, and the texture
    // pack it is played in, by file name.
    u16 screen = 0;
    u8 world = 0;
    u8 distance = 0;
    std::string pack;

    // **The host's pairing screen is up**, and nobody need be Player 1 there yet:
    // a gamepad may close it (`PadClient::requestClosePairing`). And who is in,
    // with which of them this one is. `PadHost` fills these in itself.
    bool pairing = false;
    u8 seat = 0;
    Seat seats[kMaxPads];

    bool operator==(const State& o) const
    {
        for (int i = 0; i < kMaxPads; ++i) {
            if (!(seats[i] == o.seats[i])) {
                return false;
            }
        }
        return player == o.player && style == o.style && menuUp == o.menuUp
               && styles == o.styles && screen == o.screen && world == o.world
               && distance == o.distance && pack == o.pack && pairing == o.pairing
               && seat == o.seat;
    }
};

// Samples in, one frame's worth of presses out.
class InputFold {
public:
    struct Frame {
        u32 hold = 0, trigger = 0, release = 0;
        Input now;  // the sticks and the finger
    };

    void reset();
    // `count` samples, oldest first, the last of them numbered `newest`.
    // Anything already seen is passed over.
    void add(u16 newest, const Input* samples, int count, u32 nowMs);
    // Everything since the last call. **A press that was over before the frame
    // came is still held for that one frame**, as a finger tapping too fast for
    // the console would be. And a finger that was lifted and is down again gets a
    // frame without it in between, or two taps would be one.
    Frame take(u32 nowMs);

private:
    Input last_;
    u16 seen_ = 0;
    bool any_ = false;
    u32 heardMs_ = 0;
    u32 pressed_ = 0;   // went down since the last `take`
    u32 held_ = 0;      // what the last `take` said was held
    bool tapped_ = false;  // a finger landed, there, and no `take` has said so
    u16 tapX_ = 0, tapY_ = 0;
    bool touchTold_ = false;  // what the last `take` said of it
};

// ---------------------------------------------------------------------------

// **The host's end**: up to four gamepads, who may come in, and how long the
// radio has to stay up for them.
class PadHost {
public:
    PadHost();

    // A radio that has just come up, or is about to go: everybody is forgotten.
    void reset();

    // **Whether a console not seen before may come in.** Only while the screen
    // that pairs them is up; one that was here before may always come back.
    void setOpen(bool open)
    {
        open_ = open;
        closeAsked_ = false;
    }
    bool open() const { return open_; }
    // Whether a gamepad asked for that screen to be closed, once.
    bool takeCloseRequest()
    {
        const bool asked = closeAsked_;
        closeAsked_ = false;
        return asked;
    }

    // What this build can show, for `State::styles`, and which game it is.
    // Before anybody is in.
    void setStyles(u8 styles) { styles_ = styles; }
    void setVersion(std::string version) { version_ = std::move(version); }

    // Once a frame: reads what arrived, notices who went, sends what is due.
    void pump(u32 nowMs, link::Datagrams& datagrams);

    // **This console is about to stop for a while** (a library applet): the
    // gamepads are asked to be patient. Sent at once.
    void announceAway(u32 nowMs, u32 ms, link::Datagrams& datagrams);

    // Sends one away for good, or all of them: not welcome back until the
    // pairing screen is open again.
    void dismiss(int pad, const char* why, u32 nowMs, link::Datagrams& datagrams);
    void dismissAll(const char* why, u32 nowMs, link::Datagrams& datagrams);

    int connectedCount() const;
    bool connected(int pad) const { return valid(pad) && pads_[pad].phase == Phase::Here; }
    // **Whether the radio is still needed**: somebody is here, or was until a
    // moment ago and did not say goodbye. The pairing screen is the caller's
    // own reason.
    bool needed(u32 nowMs) const;

    const Hello& info(int pad) const { return pads_[pad].hello; }
    u16 node(int pad) const { return pads_[pad].node; }
    u32 rttMs(int pad) const { return pads_[pad].peer.rttMs(); }
    Style style(int pad) const { return pads_[pad].state.style; }
    // Ignored for one the host cannot show.
    void setStyle(int pad, Style style);
    // The next style round, for a button that only says "another one".
    void cycleStyle(int pad);
    // Who it plays as and whether a menu is up, as they are now. Sent when they
    // change.
    void setPlace(int pad, int player, bool menuUp);
    // What it is being sent, the same way.
    void setScreen(int pad, u16 screen, u8 world, u8 distance, const std::string& pack);
    // Goes up each time a console comes in here, the same one again included.
    u32 arrivals(int pad) const { return valid(pad) ? pads_[pad].arrivals : 0; }

    InputFold::Frame takeInput(int pad, u32 nowMs);

private:
    enum class Phase : u8 { Free, Here, Lost };

    struct Pad {
        Phase phase = Phase::Free;
        u16 node = 0;
        u32 heardMs = 0;
        u32 lostMs = 0;
        link::Peer peer;
        Hello hello;
        State state;
        State told;
        bool tell = false;  // `told` is not what the gamepad knows yet
        InputFold input;
        bool leaving = false;  // it said goodbye
        u32 arrivals = 0;
    };

    struct Door {
        bool asked = false;
        Hello hello;
    };

    bool valid(int pad) const { return pad >= 0 && pad < kMaxPads; }
    int padAt(u16 node) const;
    void arrive(u16 node, const u8* data, usize size, u32 nowMs, link::Datagrams& datagrams);
    // A Hello that begins another connection than the one `pad` has.
    bool startsOver(int pad, const u8* data, usize size, u32 nowMs);
    void lose(Pad& pad, u32 nowMs);
    void seatEverybody();
    void refuse(u16 node, bool lost, const char* why, u32 nowMs, link::Datagrams& datagrams);
    bool remembered(const u8* token) const;
    void remember(const u8* token);
    void forget(const u8* token);

    static void onMessage(void* ctx, link::Msg kind, const u8* body, usize size);
    static void onDoor(void* ctx, link::Msg kind, const u8* body, usize size);

    Pad pads_[kMaxPads];
    // Reads the first words of somebody who is not in yet, and turns them away.
    link::Peer door_;
    u8 known_[kRemembered][kTokenBytes] = {};
    int knownCount_ = 0;
    bool open_ = false;
    bool closeAsked_ = false;
    u8 styles_ = 0;
    std::string version_;
    u32 lastPumpMs_ = 0;
    bool pumped_ = false;
    std::vector<u8> frame_;
    std::vector<u8> body_;
    u32 nowMs_ = 0;  // for the sinks, inside `pump`
};

// **The gamepad's end.** `node` is the host's.
class PadClient {
public:
    enum class Phase : u8 { Idle, Joining, Here, Ended };

    PadClient();

    void start(u16 node, const Hello& hello, u32 nowMs);
    // This frame's sample. Kept even while joining, so nothing is pressed twice.
    void setInput(const Input& input);
    void requestStyle(Style style);
    // Nothing happens where the host's pairing screen is not up (any more).
    void requestClosePairing() { closeWanted_ = true; }
    void receive(const u8* data, usize size, u32 nowMs);
    // Once a frame, after `receive` and `setInput`.
    void pump(u32 nowMs, link::Datagrams& datagrams);
    // Says goodbye. The datagram is on the wire when this returns.
    void leave(u32 nowMs, link::Datagrams& datagrams);
    // The radio says the host is gone.
    void drop(const char* why);

    Phase phase() const { return phase_; }
    const State& state() const { return state_; }
    // Why it `Ended`, in words for a screen.
    const std::string& reason() const { return reason_; }
    // **It ended by accident** -- silence, or a host that had given up waiting
    // -- so `start` again may well be let back in.
    bool lost() const { return lost_; }
    u32 rttMs() const { return peer_.rttMs(); }

private:
    static void onMessage(void* ctx, link::Msg kind, const u8* body, usize size);
    void end(std::string reason, bool lost = false);

    link::Peer peer_;
    Phase phase_ = Phase::Idle;
    u16 node_ = 0;
    u16 attempt_ = 0;
    u32 startedMs_ = 0;
    u32 lastPumpMs_ = 0;
    State state_;
    std::string reason_;
    bool lost_ = false;
    Input history_[kInputHistory];
    int historyCount_ = 0;
    u16 newest_ = 0;
    bool styleWanted_ = false;
    bool closeWanted_ = false;
    Style wanted_ = Style::DualScreen;
    u32 nowMs_ = 0;
    std::vector<u8> body_;
};

// ---- bodies, big-endian as everything on the link is ----------------------

void encode(const Hello& value, std::vector<u8>* out);
void encode(const State& value, std::vector<u8>* out);
void encodeInput(u16 newest, const Input* samples, int count, std::vector<u8>* out);

// False when the body is short or makes no sense; `*out` is then not to be used.
bool decode(const u8* body, usize size, Hello* out);
bool decode(const u8* body, usize size, State* out);
// `samples` has room for `kInputHistory`.
bool decodeInput(const u8* body, usize size, u16* newest, Input* samples, int* count);

}  // namespace mc::net::pad
