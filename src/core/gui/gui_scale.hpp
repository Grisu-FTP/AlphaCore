#pragma once

// **How many screen pixels one GUI pixel is**: a1.1.2's `ScaledResolution`, and
// the GUI scale setting on top of it (settings/settings_file.hpp, a percentage
// of what the original would pick).

#include "core/settings/settings_file.hpp"

namespace mc::gui {

// The least GUI room a scaled-up screen may be left with: a container window is
// 176 x 166 and a settings row 260 wide, and a size past that cuts them off.
inline constexpr int kScaledMinWidth = 280;
inline constexpr int kScaledMinHeight = 170;

// The largest whole scale that leaves at least 320 x 240, a1.1.2's own rule.
constexpr int originalGuiScale(int width, int height)
{
    int scale = 1;
    while (width / (scale + 1) >= 320 && height / (scale + 1) >= 240) {
        ++scale;
    }
    return scale;
}

// The same with the player's percentage, always a whole number of pixels.
constexpr int guiScaleFor(int width, int height, int percent)
{
    const int clamped = percent < settings::kMinGuiScale
                            ? settings::kMinGuiScale
                            : (percent > settings::kMaxGuiScale ? settings::kMaxGuiScale : percent);
    const int base = originalGuiScale(width, height);
    int scale = (base * clamped + 50) / 100;
    while (scale > base && (width / scale < kScaledMinWidth || height / scale < kScaledMinHeight)) {
        --scale;
    }
    return scale < 1 ? 1 : scale;
}

// **For a part of a split screen.** The same rule, but not down to one pixel a pixel
// where two still leave the room a window needs: half of a console in the hand is
// 1280 x 360, and nobody reads an eight-line font on it.
constexpr int paneGuiScale(int width, int height, int percent)
{
    const int scale = guiScaleFor(width, height, percent);
    const bool roomForTwo = width / 2 >= kScaledMinWidth && height / 2 >= kScaledMinHeight;
    return scale < 2 && percent >= 100 && roomForTwo ? 2 : scale;
}

}  // namespace mc::gui
