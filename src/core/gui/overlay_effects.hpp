#pragma once

// The two moving parts of `GuiIngame`'s overlay that are arithmetic rather than
// drawing: how dark the vignette is this frame, and how far a picked-up stack's
// icon has popped. What draws them is the platform's. See record_message.hpp for
// the third.

#include "core/util/types.hpp"

namespace mc::gui {

// **`GuiIngame.renderVignette`'s darkness**, 0 in full light to 1 in none. It
// follows the brightness at the eye by a hundredth of the difference **a
// frame**, which is the jar's own step and why walking into a cave darkens the
// edges over a second or two rather than at the door.
class VignetteLevel {
public:
    // One frame, `eyeBrightness` 0..1. Answers the new level, which tints the
    // sheet drawn with ZERO, ONE_MINUS_SRC_COLOR.
    float step(float eyeBrightness);
    float level() const { return level_; }
    // **A new world opens out of the dark**: `prevVignetteBrightness` starts at 1, so
    // the edges clear over the first second or two.
    void reset() { level_ = 1.0f; }

private:
    float level_ = 1.0f;
};

// **The pickup pop**, `GuiIngame.renderInventorySlot`: for five ticks after a
// stack grows its icon is drawn squeezed by (1/f, (f+1)/2) about (x+8, y+12),
// f = 1 + (animationsToGo - partial) / 5. Pixels, for a 16-pixel icon at (x, y).
struct IconRect {
    float x = 0.0f, y = 0.0f, w = 16.0f, h = 16.0f;
};
IconRect pickupPop(float x, float y, int animationsToGo, float partial);

}  // namespace mc::gui
