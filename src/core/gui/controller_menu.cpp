#include "core/gui/controller_menu.hpp"

#include <algorithm>
#include <cstdlib>

namespace mc::gui {

namespace {

constexpr int kMargin = 8;  // clear of the screen's sides
constexpr int kPlayerWidth = 64;
constexpr int kPlayerHeight = 68;
constexpr int kPlayerGap = 10;
constexpr int kBenchWidth = 40;
constexpr int kBenchHeight = 50;
constexpr int kBenchGap = 6;
constexpr int kGlyph = 8;
constexpr int kBackWidth = 120;
constexpr int kBackHeight = 16;
constexpr int kSideWidth = 150;     // the buttons beside it, at most
constexpr int kSideNarrowest = 120;  // and what their words need
constexpr int kSideGap = 6;
constexpr int kUnlockPresses = 3;

// A row of `count` squares in the middle of the screen: the gap goes first when
// there is not the room, and then the squares narrow.
void layRow(MenuRect* out, int count, int width, int y, int squareW, int squareH, int gap)
{
    if (count <= 0) {
        return;
    }
    const int room = width - 2 * kMargin;
    while (gap > 0 && count * squareW + (count - 1) * gap > room) {
        --gap;
    }
    if (count * squareW > room) {
        squareW = room / count;
    }
    int x = (width - (count * squareW + (count - 1) * gap)) / 2;
    for (int i = 0; i < count; ++i) {
        out[i] = MenuRect{x, y, squareW, squareH};
        x += squareW + gap;
    }
}

// The square of a row nearest under a place along it.
int nearest(const MenuRect* row, int count, int x)
{
    int best = 0, bestAway = 1 << 30;
    for (int i = 0; i < count; ++i) {
        const int away = std::abs(row[i].x + row[i].w / 2 - x);
        if (away < bestAway) {
            best = i;
            bestAway = away;
        }
    }
    return best;
}

}  // namespace

ControllerMenuLayout controllerMenuLayout(int width, int height, int players, int bench)
{
    ControllerMenuLayout l;
    l.width = width;
    l.height = height;
    l.players = std::clamp(players, 0, play::kMaxPlayers);
    l.bench = std::clamp(bench, 0, play::kMaxPads);

    // **What is left over goes between the parts**, a share each, and no further
    // than reads as one screen.
    constexpr int kFixed = kGlyph + kPlayerHeight + kGlyph + 3 + kBenchHeight + kGlyph + kBackHeight;
    const int gap = std::clamp((height - kFixed) / 6, 2, 14);
    int y = std::max(2, (height - kFixed - 4 * gap) / 2);
    l.titleY = y;
    y += kGlyph + gap;
    layRow(l.player, l.players, width, y, kPlayerWidth, kPlayerHeight, kPlayerGap);
    y += kPlayerHeight + gap;
    l.benchLabelY = y;
    y += kGlyph + 3;
    layRow(l.unassigned, l.bench, width, y, kBenchWidth, kBenchHeight, kBenchGap);
    y += kBenchHeight + gap;
    l.hintY = y;
    y += kGlyph + gap;
    l.back = MenuRect{(width - kBackWidth) / 2, y, kBackWidth, kBackHeight};
    const int side = std::min(kSideWidth, l.back.x - kSideGap - kMargin / 2);
    if (side >= kSideNarrowest) {
        l.pair = MenuRect{l.back.x - kSideGap - side, y, side, kBackHeight};
        l.connect = MenuRect{l.back.x + l.back.w + kSideGap, y, side, kBackHeight};
    }
    return l;
}

PadSquareLayout padSquareLayout(const MenuRect& square, bool player)
{
    PadSquareLayout l;
    const int middle = square.x + square.w / 2;
    l.artX = middle - kPadArtWidth / 2;
    l.artY = square.y + 2;
    l.pictureEdge = player ? kPlayerPictureEdge : kBenchPictureEdge;
    l.pictureX = middle - l.pictureEdge / 2;
    l.pictureY = l.artY + kPadArtHeight + 1;
    l.nameX = middle;
    l.lightsX = middle - kPadLightsWidth / 2;
    l.lightsY = l.pictureY + l.pictureEdge + 2;
    l.nameY = l.lightsY + kPadLightsHeight + 2;
    return l;
}

void ControllerMenu::open()
{
    cursor_ = play::PadPlace{true, 0};
    back_ = false;
    pressed_ = Spot{};
    chosenPad_ = -1;
    unlockPresses_ = 0;
    unlocked_ = false;
}

ControllerMenu::Spot ControllerMenu::spotAt(const ControllerMenuLayout& layout, int x, int y)
{
    Spot spot;
    if (layout.back.contains(x, y)) {
        spot.hit = spot.back = true;
        return spot;
    }
    if (layout.pair.contains(x, y) || layout.connect.contains(x, y)) {
        spot.hit = true;
        spot.pair = layout.pair.contains(x, y);
        spot.connect = !spot.pair;
        return spot;
    }
    for (int i = 0; i < layout.players; ++i) {
        if (layout.player[i].contains(x, y)) {
            spot.hit = true;
            spot.place = play::PadPlace{true, i};
            return spot;
        }
    }
    for (int i = 0; i < layout.bench; ++i) {
        if (layout.unassigned[i].contains(x, y)) {
            spot.hit = true;
            spot.place = play::PadPlace{false, i};
            return spot;
        }
    }
    return spot;
}

void ControllerMenu::goTo(const Spot& spot)
{
    if (!spot.hit || spot.pair || spot.connect) {
        return;  // the cursor has no place on those two
    }
    back_ = spot.back;
    if (!spot.back) {
        cursor_ = spot.place;
    }
}

// One step of the cursor. Up and down keep to the column as well as two rows of
// different lengths allow; no wrapping, as nowhere in these menus.
bool ControllerMenu::step(const ControllerMenuInput& in, const ControllerMenuLayout& layout)
{
    const play::PadPlace before = cursor_;
    const bool wasBack = back_;
    const int x = layout.square(cursor_).x + layout.square(cursor_).w / 2;
    const bool hasBench = layout.bench > 0;
    if (in.up) {
        if (back_) {
            // Back to the square Back was reached from.
            back_ = false;
        } else if (!cursor_.player) {
            cursor_ = play::PadPlace{true, nearest(layout.player, layout.players, x)};
        }
    } else if (in.down && !back_) {
        if (cursor_.player && hasBench) {
            cursor_ = play::PadPlace{false, nearest(layout.unassigned, layout.bench, x)};
        } else {
            back_ = true;
        }
    } else if (!back_ && (in.left || in.right)) {
        const int count = cursor_.player ? layout.players : layout.bench;
        cursor_.index = std::clamp(cursor_.index + (in.right ? 1 : -1), 0, count - 1);
    }
    return back_ != wasBack || !(cursor_ == before);
}

ControllerMenu::Action ControllerMenu::press(play::PlayerSlots& slots)
{
    if (back_) {
        slots.finish();
        return Action::Close;
    }
    return slots.act(cursor_) ? Action::Changed : Action::None;
}

ControllerMenu::Action ControllerMenu::chooseUser(const play::PlayerSlots& slots)
{
    const int pad = back_ || slots.held() >= 0 ? -1 : slots.padAt(cursor_);
    if (pad < 0) {
        return Action::None;
    }
    if (cursor_ == play::PadPlace{true, 0}) {
        return Action::FixedUser;
    }
    chosenPad_ = pad;
    return Action::ChooseUser;
}

ControllerMenu::Action ControllerMenu::connect(const ControllerMenuOffer& offer) const
{
    return !offer.connect                          ? Action::None
           : offer.connectLocked && !unlocked_ ? Action::Locked
                                                   : Action::Connect;
}

ControllerMenu::Action ControllerMenu::changeStyle(const play::PlayerSlots& slots,
                                                   const ControllerMenuOffer& offer)
{
    const int pad = back_ || slots.held() >= 0 ? -1 : slots.padAt(cursor_);
    if (pad < 0 || (offer.styled >> pad & 1u) == 0) {
        return Action::None;
    }
    chosenPad_ = pad;
    return Action::ChangeStyle;
}

ControllerMenu::Action ControllerMenu::update(const ControllerMenuInput& in,
                                              const ControllerMenuLayout& layout,
                                              play::PlayerSlots& slots,
                                              const ControllerMenuOffer& offer)
{
    // **Three in a row**: anything else in between starts the count again.
    if (in.accept || in.back || in.user || in.pair || in.connect || in.style || in.touchHeld) {
        unlockPresses_ = 0;
    }
    if (in.unlock && offer.connect && offer.connectLocked && !unlocked_
        && ++unlockPresses_ >= kUnlockPresses) {
        unlocked_ = true;
        return Action::Unlocked;
    }

    // The rows can be shorter than they were: undocked, or a controller gone.
    const int count = cursor_.player ? layout.players : layout.bench;
    if (count == 0) {
        cursor_ = play::PadPlace{true, 0};
    } else if (cursor_.index >= count) {
        cursor_.index = count - 1;
    }

    const play::PadPlace before = cursor_;
    const bool wasBack = back_;
    const auto moved = [&] {
        return back_ != wasBack || !(cursor_ == before) ? Action::Moved : Action::None;
    };
    if (in.touchHeld) {
        const Spot spot = spotAt(layout, in.x, in.y);
        goTo(spot);
        pressed_ = spot;
        return moved();
    }
    if (in.touchUp) {
        const Spot spot = spotAt(layout, in.x, in.y);
        const bool same = pressed_.hit && pressed_ == spot;
        pressed_ = Spot{};
        if (!same) {
            return Action::None;
        }
        if (spot.pair || spot.connect) {
            if (slots.held() >= 0) {
                return Action::None;
            }
            return spot.connect ? connect(offer) : offer.pair ? Action::Pair : Action::None;
        }
        goTo(spot);
        if (!back_ && slots.held() < 0 && slots.padAt(cursor_) >= 0) {
            // **A tap on the user's picture or name is the way to the list of
            // users** for somebody with no buttons under their finger.
            const PadSquareLayout inside = padSquareLayout(layout.square(cursor_), cursor_.player);
            if (in.y >= inside.pictureY) {
                return chooseUser(slots);
            }
        }
        return press(slots);
    }
    if (in.pointed) {
        goTo(spotAt(layout, in.x, in.y));
    }
    if (in.back) {
        if (slots.held() >= 0) {
            slots.cancel();
            return Action::Changed;
        }
        slots.finish();
        return Action::Close;
    }
    if (in.accept) {
        return press(slots);
    }
    if (in.user) {
        return chooseUser(slots);
    }
    // What is in the hand is put down first.
    if (slots.held() < 0) {
        if (in.pair && offer.pair) {
            return Action::Pair;
        }
        if (in.connect && offer.connect) {
            return connect(offer);
        }
    }
    if (in.style) {
        return changeStyle(slots, offer);
    }
    step(in, layout);
    return moved();
}

}  // namespace mc::gui
