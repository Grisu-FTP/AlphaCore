// A gamepad's own buttons. See pad_panel.hpp.

#include "core/gui/pad_panel.hpp"

#include <algorithm>

namespace mc::gui {

namespace {

// Half of the title's buttons with their outline (220 pixels and two a side).
constexpr int kMenuHalf = 112;
constexpr int kCornerMargin = 6, kCornerGap = 4, kCornerHeight = 16;
// The longest style's name and a little, and no wider than it has to be.
constexpr int kCornerLeast = 80, kCornerMost = 92;

constexpr int kSquareEdge = 50, kSquareGap = 14;
constexpr int kSeatWidth = 56, kSeatHeight = 42, kSeatGap = 8;
constexpr int kCaptionRoom = 26;

}  // namespace

PadCorners padCorners(int width, int height)
{
    const int room = width / 2 - kMenuHalf - kCornerGap - kCornerMargin;
    const int w = std::clamp(room, kCornerLeast, kCornerMost);
    const int x = width - kCornerMargin - w;
    PadCorners out;
    out.style = {x, height - kCornerMargin - kCornerHeight, w, kCornerHeight};
    out.disconnect = {x, kCornerMargin, w, kCornerHeight};
    return out;
}

PadPanelLayout padPanelLayout(int width, int height)
{
    PadPanelLayout out;
    out.titleY = 16;
    out.statusY = 32;
    out.hintY = height - 18;
    const int top = out.statusY + 14, bottom = out.hintY - 8;
    const int middle = (top + bottom) / 2;

    const int left = width / 4, right = width - width / 4;
    const int squaresTop = middle - (kSquareEdge + kCaptionRoom) / 2;
    const int squaresLeft = left - (2 * kSquareEdge + kSquareGap) / 2;
    out.exitPairing = {squaresLeft, squaresTop, kSquareEdge, kSquareEdge};
    out.disconnect = {squaresLeft + kSquareEdge + kSquareGap, squaresTop, kSquareEdge,
                      kSquareEdge};
    out.captionX = left;
    out.captionY = squaresTop + kSquareEdge + 8;

    const int seatsHeight = 2 * kSeatHeight + kSeatGap;
    const int seatsLeft = right - (2 * kSeatWidth + kSeatGap) / 2;
    for (int i = 0; i < kPadPanelSeats; ++i) {
        out.seat[i] = {seatsLeft + i % 2 * (kSeatWidth + kSeatGap),
                       middle - seatsHeight / 2 + i / 2 * (kSeatHeight + kSeatGap), kSeatWidth,
                       kSeatHeight};
    }
    out.dividerX = width / 2;
    out.dividerTop = middle - seatsHeight / 2 - 4;
    out.dividerBottom = middle + seatsHeight / 2 + 4;
    return out;
}

PadPanel::Spot PadPanel::update(const PadPanelInput& in, const PadPanelLayout& layout,
                                bool pairing)
{
    if (pairing != pairing_) {
        pairing_ = pairing;
        cursor_ = pairing ? Spot::ExitPairing : Spot::None;
    }
    const auto spotAt = [&](int x, int y) {
        return pairing && layout.exitPairing.contains(x, y) ? Spot::ExitPairing
               : layout.disconnect.contains(x, y)           ? Spot::Disconnect
                                                            : Spot::None;
    };
    if (in.touched) {
        const Spot at = spotAt(in.x, in.y);
        held_ = touched_ ? held_ && at == pressed_ : at != Spot::None;
        pressed_ = at;
        touched_ = true;
        if (held_) {
            cursor_ = at;
        }
        return Spot::None;
    }
    if (touched_) {
        touched_ = false;
        const Spot entered = held_ ? pressed_ : Spot::None;
        held_ = false;
        pressed_ = Spot::None;
        // Gone in the meantime: the other console closed it.
        return entered == Spot::ExitPairing && !pairing ? Spot::None : entered;
    }
    if (in.right || in.down) {
        cursor_ = pairing && cursor_ == Spot::None ? Spot::ExitPairing : Spot::Disconnect;
    } else if (in.left || in.up) {
        cursor_ = pairing ? Spot::ExitPairing : Spot::Disconnect;
    } else if (in.accept) {
        return cursor_;
    } else if (in.back && pairing) {
        return Spot::ExitPairing;
    }
    return Spot::None;
}

}  // namespace mc::gui
