#pragma once

// **Which controller is which player**: the controllers a console has connected,
// the player slots they sit in, the unassigned ones beside them, and the one a
// Controllers screen has picked up.
//
// The port says what is connected, once a frame (`sync`), and how many players
// there can be right now (`setPlayerCount`) -- a console may allow more of them
// on a television than in the hand, and that is the port's number, not core's.
// Everything else is here:
//
//   * **Player 1 always gets a controller by itself**; every other one starts
//     unassigned, until it is moved in the Controllers screen or `join`s.
//   * Until somebody presses something, Player 1 is only the likeliest guess (the
//     connected controller with the lowest id). The first press settles it.
//   * When Player 1's controller goes, the next one to connect takes the slot,
//     or the first one to press a button. Nothing but Player 1 moves a menu, so
//     an empty slot that nothing could fill would be the end of the menus.
//   * **Slots follow the console's own controller ids, users follow the
//     controller.** A console that reorders its controllers behind our back gets
//     the order it asked for, and each person keeps their name, as far as type
//     and colours can tell two controllers apart.

#include "core/play/player_profile.hpp"
#include "core/util/types.hpp"

#include <vector>

namespace mc::play {

// Room, not policy: how many there *are* is the port's to say.
inline constexpr int kMaxPlayers = 8;
inline constexpr int kMaxPads = 16;

// One connected controller, in the port's words.
struct PadInfo {
    // Names the controller for as long as it stays connected; 0 to
    // `kMaxPads - 1`. The lower one is preferred for Player 1.
    u8 id = 0;
    // Which picture it has. Core only compares it.
    u8 kind = 0;
    // Its left and right colour as 0xRRGGBB, or zero where it has none or the
    // console has not said yet.
    u32 colour[2] = {0, 0};
};

// A square of the Controllers screen.
struct PadPlace {
    bool player = true;  // a player slot; otherwise an unassigned one
    int index = -1;

    bool valid() const { return index >= 0; }
    bool operator==(const PadPlace& o) const { return player == o.player && index == o.index; }
};

class PlayerSlots {
public:
    PlayerSlots();

    // The user Player 1 always plays as, whichever controller is in the slot.
    void setPrimaryUser(const UserRef& user) { primary_ = user; }

    // **The guests there are**, in the order a slot is given one for want of anybody
    // chosen: the console's local profiles. A controller whose guest is not among them
    // any more has nobody, or the next that is free. Until this is called there are
    // Guest 1 and up, as many as anybody could need.
    void setGuests(const std::vector<UserRef>& guests);

    // How many player slots there are now, 1 to `kMaxPlayers`. Fewer than
    // before: the controllers in the slots that went are unassigned, and go back
    // when the slots do, unless they were moved meanwhile.
    void setPlayerCount(int count);
    int playerCount() const { return playerCount_; }

    // What is connected now. Cheap when nothing changed, so it is called every
    // frame. True when something did.
    bool sync(const PadInfo* pads, int count);

    // `id` pressed something this frame. True when that filled an empty Player 1
    // slot: the press was an answer to "press any button" and is nothing else.
    bool pressed(int id);

    // **`id` is Player 1 from now on**, changing places with whoever was: the way
    // out for a Controllers screen that listens to the wrong one. Nothing stays
    // in the hand. False when it already is the one the menus listen to.
    bool takeOver(int id);

    // **Into the first free player slot**, for "press + to join". The player it
    // is now, or -1 when there is no room (or no such controller).
    int join(int id);

    // ---- What is where -----------------------------------------------------

    int padCount() const { return connectedCount_; }
    // As many unassigned slots as there are controllers.
    int benchCount() const { return connectedCount_; }
    bool connected(int id) const { return id >= 0 && id < kMaxPads && pads_[id].connected; }
    const PadInfo& pad(int id) const { return pads_[id].info; }
    // The controller in a place, or -1.
    int padAt(const PadPlace& place) const;
    int padFor(int player) const { return padAt(PadPlace{true, player}); }
    // Where a controller is; invalid while it is in the hand or gone.
    PadPlace placeOf(int id) const;

    // **The controller the menus listen to**: Player 1's, or the one that was
    // until the Controllers screen picked it up and left the slot empty. -1 when
    // there is none, which is what `playerOneLost` says.
    int menuPad() const;
    // Player 1 had a controller and has none now.
    bool playerOneLost() const { return !provisional_ && menuPad() < 0; }

    // ---- The hand ----------------------------------------------------------

    int held() const { return hand_; }
    // Picks up what is in `place`, or puts down what is held: on an occupied
    // place the two change over, as with a stack in an inventory. False when
    // there was nothing to do.
    bool act(const PadPlace& place);
    // Puts what is held back where the last empty place was left.
    void cancel();
    // The screen is closing: nothing stays in the hand, and Player 1 is not left
    // without a controller.
    void finish();

    // ---- Who ---------------------------------------------------------------

    // Who plays on a controller where it is now: the primary user in slot 1, the
    // chosen one elsewhere, a guest for a player nobody was chosen for, and
    // nobody (`None`) for an unassigned one, or when there are no more guests.
    UserRef userOf(int id) const;
    // Whether that was picked by somebody, rather than a guest for want of it.
    bool userChosen(int id) const { return connected(id) && pads_[id].chosen; }
    // A user chosen for a controller, which then carries it around.
    void chooseUser(int id, const UserRef& user);
    // Whether `user` was chosen for a controller other than `id`. **Not the one in slot
    // 1**, which plays as the primary user: it keeps who it was for when it leaves that
    // slot, but only until somebody else is given them. Nor a guest a slot has for want
    // of anybody: it goes to whoever picks it, and the slot gets another.
    bool taken(const UserRef& user, int id) const;

private:
    // Whether a controller other than `id` has `user`, playing as them or not.
    bool kept(const UserRef& user, int id) const;
    // Gives a user to a controller, and takes it from the one that only kept it.
    void give(int id, const UserRef& user);

    struct Pad {
        PadInfo info;
        bool connected = false;
        UserRef user;
        bool chosen = false;  // `user` was picked, rather than a guest by default
        i8 slot = -1;         // the player slot it left when it disconnected
    };
    // A controller that went, remembered so it can come back as itself.
    struct Lost {
        PadInfo info;
        UserRef user;
        bool chosen = false;
        bool used = false;
    };

    void depart(int id);
    void arrive(const PadInfo& info);
    void recallUser(int id);
    // Takes `id` out of wherever it is, and puts it somewhere.
    void clear(int id);
    void put(int id, const PadPlace& place);
    void toBench(int id);
    void settleBench();
    void refreshGuest(int id);
    int* at(const PadPlace& place);

    UserRef primary_;
    std::vector<UserRef> guests_;
    int playerCount_ = 1;
    int connectedCount_ = 0;
    Pad pads_[kMaxPads];
    Lost lost_[kMaxPads];
    int lostNext_ = 0;
    int players_[kMaxPlayers];
    int bench_[kMaxPads];
    // Who was in a slot when `setPlayerCount` took it away, or -1.
    int parked_[kMaxPlayers];
    int hand_ = -1;
    PadPlace home_;    // the place the hand left empty
    int driver_ = -1;  // Player 1's controller, picked up out of its slot
    bool provisional_ = true;
};

}  // namespace mc::play
