#pragma once

// **A stick that scrolls a list by rows, smoothly.** Rows a second follow the
// tilt; the part of a row not yet moved is kept between frames, and a scroll
// bar's thumb can ride it (`fraction`) so it moves while the rows still step.

namespace mc::gui {

class SmoothScroll {
public:
    static constexpr float kRowsPerSecond = 12.0f;

    // Once a frame with the stick's tilt, +1 down, its dead zone already out.
    // `row` is the first row shown and `last` the furthest that may be. Returns
    // how many rows to move by, never past either end.
    int step(float tilt, float dt, int row, int last)
    {
        if (tilt == 0.0f || last <= 0) {
            fraction_ = 0.0f;
            return 0;
        }
        fraction_ += tilt * kRowsPerSecond * dt;
        const int whole = int(fraction_);  // towards zero, either way
        int target = row + whole;
        target = target < 0 ? 0 : (target > last ? last : target);
        fraction_ -= float(whole);
        if ((target == 0 && fraction_ < 0.0f) || (target == last && fraction_ > 0.0f)) {
            fraction_ = 0.0f;  // at an end there is nothing to be part way to
        }
        return target - row;
    }

    // Part of a row past the one shown, -1 to 1.
    float fraction() const { return fraction_; }
    void reset() { fraction_ = 0.0f; }

private:
    float fraction_ = 0.0f;
};

}  // namespace mc::gui
