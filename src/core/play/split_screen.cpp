#include "core/play/split_screen.hpp"

#include <cmath>

namespace mc::play {

namespace {

// The widest a part is looked out of. The game's 70 degrees reach it at about 2.47
// to 1, so no whole screen is touched, whatever its shape.
constexpr float kWidestDegrees = 120.0f;
constexpr float kDegrees = 3.14159265358979f / 180.0f;

}  // namespace

int splitScreen(int count, int width, int height, settings::SplitLayout layout, Pane* out)
{
    count = count > kMaxPanes ? kMaxPanes : count;
    if (count <= 0) {
        return 0;
    }
    // What an odd size leaves over goes to the far half.
    const int left = width / 2;
    const int top = height / 2;
    const int right = width - left;
    const int bottom = height - top;
    const bool across = layout == settings::SplitLayout::TopBottom;
    switch (count) {
    case 1:
        out[0] = Pane{0, 0, width, height};
        break;
    case 2:
        out[0] = across ? Pane{0, 0, width, top} : Pane{0, 0, left, height};
        out[1] = across ? Pane{0, top, width, bottom} : Pane{left, 0, right, height};
        break;
    case 3:
        out[0] = across ? Pane{0, 0, width, top} : Pane{0, 0, left, height};
        out[1] = across ? Pane{0, top, left, bottom} : Pane{left, 0, right, top};
        out[2] = Pane{left, top, right, bottom};
        break;
    default:
        out[0] = Pane{0, 0, left, top};
        out[1] = Pane{left, 0, right, top};
        out[2] = Pane{0, top, left, bottom};
        out[3] = Pane{left, top, right, bottom};
        break;
    }
    return count;
}

float paneFov(float fov, int width, int height)
{
    if (width <= 0 || height <= 0) {
        return fov;
    }
    const float aspect = float(width) / float(height);
    const float widest = std::tan(kWidestDegrees * 0.5f * kDegrees);
    const float tall = std::tan(fov * 0.5f * kDegrees);
    if (tall * aspect <= widest) {
        return fov;
    }
    return 2.0f * std::atan(widest / aspect) / kDegrees;
}

Pane boxAround(int width, int height, int screenWidth, int screenHeight)
{
    Pane box{0, 0, width, height};
    if (width <= 0 || height <= 0 || screenWidth <= 0 || screenHeight <= 0) {
        return box;
    }
    const i64 across = i64(width) * screenHeight, up = i64(height) * screenWidth;
    if (across > up) {
        box.height = int((across + screenWidth - 1) / screenWidth);
        box.y = (box.height - height) / 2;
    } else if (up > across) {
        box.width = int((up + screenHeight - 1) / screenHeight);
        box.x = (box.width - width) / 2;
    }
    return box;
}

bool JoinPrompt::press(int pad, Notice refusal, u32 nowMs)
{
    if (pad < 0 || pad >= kMaxPads) {
        return false;
    }
    if (refusal == Notice::None && notice(pad, nowMs) == Notice::Join) {
        clear(pad);
        return true;
    }
    entries_[pad].notice = refusal == Notice::None ? Notice::Join : refusal;
    entries_[pad].atMs = nowMs;
    return false;
}

JoinPrompt::Notice JoinPrompt::notice(int pad, u32 nowMs) const
{
    if (pad < 0 || pad >= kMaxPads) {
        return Notice::None;
    }
    const Entry& entry = entries_[pad];
    return u32(nowMs - entry.atMs) < kShownMs ? entry.notice : Notice::None;
}

int JoinPrompt::newest(u32 nowMs) const
{
    int best = -1;
    u32 bestAge = 0;
    for (int pad = 0; pad < kMaxPads; ++pad) {
        if (notice(pad, nowMs) == Notice::None) {
            continue;
        }
        const u32 age = u32(nowMs - entries_[pad].atMs);
        if (best < 0 || age < bestAge) {
            best = pad;
            bestAge = age;
        }
    }
    return best;
}

void JoinPrompt::clear(int pad)
{
    if (pad >= 0 && pad < kMaxPads) {
        entries_[pad] = Entry{};
    }
}

void JoinPrompt::clear()
{
    for (Entry& entry : entries_) {
        entry = Entry{};
    }
}

}  // namespace mc::play
