// The vignette's easing and the pickup pop. See overlay_effects.hpp.

#include "core/gui/overlay_effects.hpp"

namespace mc::gui {

float VignetteLevel::step(float eyeBrightness)
{
    float target = 1.0f - eyeBrightness;
    target = target < 0.0f ? 0.0f : (target > 1.0f ? 1.0f : target);
    // In double, as `prevVignetteBrightness + (f - prev) * 0.01D` is.
    level_ = float(double(level_) + double(target - level_) * 0.01);
    return level_;
}

IconRect pickupPop(float x, float y, int animationsToGo, float partial)
{
    IconRect rect;
    rect.x = x;
    rect.y = y;
    const float left = float(animationsToGo) - partial;
    if (left <= 0.0f) {
        return rect;
    }
    const float f = 1.0f + left / 5.0f;
    const float sx = 1.0f / f;
    const float sy = (f + 1.0f) / 2.0f;
    rect.x = x + 8.0f - 8.0f * sx;
    rect.y = y + 12.0f - 12.0f * sy;
    rect.w = 16.0f * sx;
    rect.h = 16.0f * sy;
    return rect;
}

}  // namespace mc::gui
