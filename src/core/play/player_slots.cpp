#include "core/play/player_slots.hpp"

#include <algorithm>

namespace mc::play {

namespace {

bool same(const PadInfo& a, const PadInfo& b)
{
    return a.kind == b.kind && a.colour[0] == b.colour[0] && a.colour[1] == b.colour[1];
}

// **The same controller, described a little differently**: its colours had not
// been read yet, or one half of a pair came off. Anything else under a known id
// is another controller.
bool related(const PadInfo& before, const PadInfo& now)
{
    if (before.colour[0] == 0 && before.colour[1] == 0) {
        return before.kind == now.kind;
    }
    return (before.colour[0] != 0 && before.colour[0] == now.colour[0])
           || (before.colour[1] != 0 && before.colour[1] == now.colour[1]);
}

}  // namespace

PlayerSlots::PlayerSlots()
{
    for (int i = 0; i < kMaxPlayers; ++i) {
        players_[i] = -1;
        parked_[i] = -1;
    }
    for (int& pad : bench_) {
        pad = -1;
    }
    for (Lost& lost : lost_) {
        lost.used = false;
    }
    for (int number = 1; number <= kMaxPads + 1; ++number) {
        guests_.push_back(UserRef::guest(number));
    }
}

void PlayerSlots::setGuests(const std::vector<UserRef>& guests)
{
    guests_ = guests;
    const auto gone = [this](const UserRef& user) {
        return user.isGuest() && std::find(guests_.begin(), guests_.end(), user) == guests_.end();
    };
    for (Pad& pad : pads_) {
        if (gone(pad.user)) {
            pad.user = UserRef{};
            pad.chosen = false;
        }
    }
    for (Lost& lost : lost_) {
        if (gone(lost.user)) {
            lost.user = UserRef{};
            lost.chosen = false;
        }
    }
    for (int i = 0; i < playerCount_; ++i) {
        if (players_[i] >= 0) {
            refreshGuest(players_[i]);
        }
    }
}

int* PlayerSlots::at(const PadPlace& place)
{
    if (place.index < 0) {
        return nullptr;
    }
    if (place.player) {
        return place.index < playerCount_ ? &players_[place.index] : nullptr;
    }
    return place.index < kMaxPads ? &bench_[place.index] : nullptr;
}

int PlayerSlots::padAt(const PadPlace& place) const
{
    const int* slot = const_cast<PlayerSlots*>(this)->at(place);
    return slot != nullptr ? *slot : -1;
}

PadPlace PlayerSlots::placeOf(int id) const
{
    if (id >= 0) {
        for (int i = 0; i < playerCount_; ++i) {
            if (players_[i] == id) {
                return PadPlace{true, i};
            }
        }
        for (int i = 0; i < kMaxPads; ++i) {
            if (bench_[i] == id) {
                return PadPlace{false, i};
            }
        }
    }
    return PadPlace{true, -1};
}

int PlayerSlots::menuPad() const
{
    return players_[0] >= 0 ? players_[0] : driver_;
}

void PlayerSlots::clear(int id)
{
    for (int& pad : players_) {
        pad = pad == id ? -1 : pad;
    }
    for (int& pad : bench_) {
        pad = pad == id ? -1 : pad;
    }
    if (hand_ == id) {
        hand_ = -1;
    }
}

void PlayerSlots::put(int id, const PadPlace& place)
{
    clear(id);
    int* slot = at(place);
    if (slot == nullptr) {
        return;
    }
    *slot = id;
    if (place == PadPlace{true, 0}) {
        driver_ = -1;
    }
    refreshGuest(id);
}

void PlayerSlots::toBench(int id)
{
    clear(id);
    for (int i = 0; i < kMaxPads; ++i) {
        if (bench_[i] < 0) {
            put(id, PadPlace{false, i});
            return;
        }
    }
}

// Every unassigned controller inside the slots there are, after one has gone and
// taken a slot with it.
void PlayerSlots::settleBench()
{
    for (int i = connectedCount_; i < kMaxPads; ++i) {
        if (bench_[i] >= 0) {
            toBench(bench_[i]);
        }
    }
    if (!home_.player && home_.index >= connectedCount_) {
        home_.index = -1;
    }
}

void PlayerSlots::refreshGuest(int id)
{
    Pad& pad = pads_[id];
    if (pad.chosen) {
        return;
    }
    const PadPlace place = placeOf(id);
    const bool needs = place.valid() && place.player && place.index > 0;
    if (!needs) {
        // In the hand it keeps what it had: it may be on its way to the next slot.
        if (place.valid()) {
            pad.user = UserRef{};
        }
        return;
    }
    if (pad.user.kind != UserRef::Kind::None) {
        return;
    }
    for (const UserRef& guest : guests_) {
        if (guest != primary_ && !kept(guest, id)) {
            pad.user = guest;
            return;
        }
    }
}

void PlayerSlots::setPlayerCount(int count)
{
    count = count < 1 ? 1 : (count > kMaxPlayers ? kMaxPlayers : count);
    if (count == playerCount_) {
        return;
    }
    if (count < playerCount_) {
        for (int i = count; i < playerCount_; ++i) {
            const int id = players_[i];
            if (id >= 0) {
                toBench(id);
                parked_[i] = id;
            }
        }
        playerCount_ = count;
        if (home_.player && home_.index >= count) {
            home_.index = -1;
        }
        return;
    }
    const int before = playerCount_;
    playerCount_ = count;
    for (int i = before; i < count; ++i) {
        const int id = parked_[i];
        parked_[i] = -1;
        const PadPlace place = placeOf(id);
        if (id >= 0 && place.valid() && !place.player) {
            put(id, PadPlace{true, i});
        }
    }
}

void PlayerSlots::depart(int id)
{
    Pad& pad = pads_[id];
    const PadPlace place = placeOf(id);
    if (hand_ == id) {
        pad.slot = home_.player ? i8(home_.index) : i8(-1);
    } else {
        pad.slot = place.valid() && place.player ? i8(place.index) : i8(-1);
    }
    Lost& lost = lost_[lostNext_];
    lostNext_ = (lostNext_ + 1) % kMaxPads;
    lost.info = pad.info;
    lost.user = pad.user;
    lost.chosen = pad.chosen;
    lost.used = true;

    clear(id);
    if (driver_ == id) {
        driver_ = -1;
    }
    for (int& parked : parked_) {
        parked = parked == id ? -1 : parked;
    }
    pad.connected = false;
    pad.user = UserRef{};
    pad.chosen = false;
    --connectedCount_;
}

// The user a controller had when it was last seen, if that is not somebody
// else's by now. The same id first: two alike cannot be told apart otherwise.
void PlayerSlots::recallUser(int id)
{
    Pad& pad = pads_[id];
    Lost* match = nullptr;
    for (Lost& lost : lost_) {
        if (lost.used && same(lost.info, pad.info)
            && (match == nullptr || lost.info.id == pad.info.id)) {
            match = &lost;
        }
    }
    if (match == nullptr) {
        return;
    }
    if (match->chosen && !taken(match->user, id)) {
        give(id, match->user);
    }
    match->used = false;
}

void PlayerSlots::arrive(const PadInfo& info)
{
    Pad& pad = pads_[info.id];
    pad.info = info;
    pad.connected = true;
    ++connectedCount_;
    recallUser(info.id);
}

bool PlayerSlots::sync(const PadInfo* pads, int count)
{
    const PadInfo* now[kMaxPads] = {};
    for (int i = 0; i < count; ++i) {
        if (pads[i].id < kMaxPads) {
            now[pads[i].id] = &pads[i];
        }
    }
    bool changed = false;
    // **Everything that went, then everything that came**, so that controllers
    // that traded ids between two frames find each other's users waiting.
    for (int id = 0; id < kMaxPads; ++id) {
        Pad& pad = pads_[id];
        if (!pad.connected || (now[id] != nullptr && same(pad.info, *now[id]))) {
            continue;
        }
        changed = true;
        if (now[id] != nullptr && related(pad.info, *now[id])) {
            pad.info = *now[id];
            if (!pad.chosen) {
                recallUser(id);
            }
            continue;
        }
        depart(id);
    }
    bool fresh[kMaxPads] = {};
    for (int id = 0; id < kMaxPads; ++id) {
        if (now[id] != nullptr && !pads_[id].connected) {
            arrive(*now[id]);
            fresh[id] = true;
            changed = true;
        }
    }
    if (!changed) {
        return false;
    }
    // Back to the slot this id had, before anybody new is given one.
    for (int id = 0; id < kMaxPads; ++id) {
        const int slot = pads_[id].slot;
        if (fresh[id] && slot >= 0 && slot < playerCount_ && players_[slot] < 0
            && (slot > 0 || menuPad() < 0)) {
            put(id, PadPlace{true, slot});
            fresh[id] = false;
        }
        if (pads_[id].connected) {
            pads_[id].slot = -1;
        }
    }
    for (int id = 0; id < kMaxPads; ++id) {
        if (!fresh[id]) {
            continue;
        }
        if (menuPad() < 0) {
            put(id, PadPlace{true, 0});
        } else {
            toBench(id);
        }
    }
    if (provisional_) {
        // Nobody has touched anything: the best guess, whatever order the
        // controllers turned up in.
        for (int id = 0; id < kMaxPads; ++id) {
            if (pads_[id].connected) {
                if (players_[0] != id) {
                    const int other = players_[0];
                    put(id, PadPlace{true, 0});
                    if (other >= 0) {
                        toBench(other);
                    }
                }
                break;
            }
        }
    }
    settleBench();
    return true;
}

bool PlayerSlots::pressed(int id)
{
    if (!connected(id)) {
        return false;
    }
    const bool guess = provisional_;
    if (!guess && menuPad() >= 0) {
        return false;
    }
    provisional_ = false;
    const int other = players_[0];
    if (other == id) {
        return false;
    }
    put(id, PadPlace{true, 0});
    if (other >= 0) {
        toBench(other);
    }
    settleBench();
    return !guess;
}

bool PlayerSlots::takeOver(int id)
{
    if (!connected(id) || id == menuPad()) {
        return false;
    }
    finish();
    provisional_ = false;
    const PadPlace place = placeOf(id);
    const int other = players_[0];
    put(id, PadPlace{true, 0});
    if (other >= 0) {
        put(other, place);
    }
    for (int& parked : parked_) {
        parked = parked == id || parked == other ? -1 : parked;
    }
    settleBench();
    return true;
}

int PlayerSlots::join(int id)
{
    if (!connected(id) || hand_ == id) {
        return -1;
    }
    const PadPlace place = placeOf(id);
    if (place.player && place.valid()) {
        return place.index;
    }
    for (int i = 0; i < playerCount_; ++i) {
        if (players_[i] < 0) {
            put(id, PadPlace{true, i});
            return i;
        }
    }
    return -1;
}

bool PlayerSlots::act(const PadPlace& place)
{
    int* slot = at(place);
    if (slot == nullptr || (!place.player && place.index >= connectedCount_)) {
        return false;
    }
    const int there = *slot;
    if (hand_ < 0) {
        if (there < 0) {
            return false;
        }
        if (place == PadPlace{true, 0}) {
            driver_ = there;
        }
        clear(there);
        hand_ = there;
        home_ = place;
    } else {
        const int placed = hand_;
        *slot = -1;
        if (there >= 0 && !pads_[there].chosen) {
            // Its guest stays with the slot, for the one coming in.
            pads_[there].user = UserRef{};
        }
        put(placed, place);
        hand_ = there;
    }
    // Moved by hand: where the slots that went away had it no longer counts.
    for (int& parked : parked_) {
        parked = parked == there || parked == padAt(place) ? -1 : parked;
    }
    return true;
}

void PlayerSlots::cancel()
{
    if (hand_ < 0) {
        return;
    }
    const int id = hand_;
    if (at(home_) != nullptr && padAt(home_) < 0) {
        put(id, home_);
    } else {
        toBench(id);
        settleBench();
    }
}

void PlayerSlots::finish()
{
    cancel();
    if (players_[0] < 0 && driver_ >= 0) {
        put(driver_, PadPlace{true, 0});
    }
    driver_ = -1;
}

UserRef PlayerSlots::userOf(int id) const
{
    if (!connected(id)) {
        return UserRef{};
    }
    if (players_[0] == id) {
        return primary_;
    }
    return pads_[id].user;
}

void PlayerSlots::chooseUser(int id, const UserRef& user)
{
    if (!connected(id) || user.kind == UserRef::Kind::None || taken(user, id)) {
        return;
    }
    give(id, user);
}

void PlayerSlots::give(int id, const UserRef& user)
{
    int before = -1;
    for (int other = 0; other < kMaxPads; ++other) {
        Pad& pad = pads_[other];
        if (pad.connected && pad.user == user) {
            pad.user = UserRef{};
            pad.chosen = false;
            before = other;
        }
    }
    pads_[id].user = user;
    pads_[id].chosen = true;
    if (before >= 0 && before != id) {
        refreshGuest(before);
    }
}

bool PlayerSlots::taken(const UserRef& user, int id) const
{
    if (user.kind == UserRef::Kind::None) {
        return false;
    }
    if (user == primary_) {
        return true;
    }
    for (int other = 0; other < kMaxPads; ++other) {
        if (other != id && other != players_[0] && pads_[other].connected
            && pads_[other].chosen && pads_[other].user == user) {
            return true;
        }
    }
    return false;
}

bool PlayerSlots::kept(const UserRef& user, int id) const
{
    for (int other = 0; other < kMaxPads; ++other) {
        if (other != id && pads_[other].connected && pads_[other].user == user) {
            return true;
        }
    }
    return false;
}

}  // namespace mc::play
