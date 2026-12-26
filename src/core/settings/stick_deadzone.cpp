#include "core/settings/stick_deadzone.hpp"

namespace mc::settings {

int clampStickDeadzone(int percent)
{
    if (percent < kMinStickDeadzone) {
        return kMinStickDeadzone;
    }
    if (percent > kMaxStickDeadzone) {
        return kMaxStickDeadzone;
    }
    return (percent + kStickDeadzoneStep / 2) / kStickDeadzoneStep * kStickDeadzoneStep;
}

float applyStickDeadzone(float value, float deadzone)
{
    constexpr float kDefault = float(kDefaultStickDeadzone) / 100.0f;

    const float size = value < 0.0f ? -value : value;
    if (size < deadzone) {
        return 0.0f;
    }
    float out = size > 1.0f ? 1.0f : size;
    // At the default and below, the reading itself; see the header.
    if (deadzone > kDefault) {
        out = kDefault + (out - deadzone) * (1.0f - kDefault) / (1.0f - deadzone);
    }
    return value < 0.0f ? -out : out;
}

}  // namespace mc::settings
