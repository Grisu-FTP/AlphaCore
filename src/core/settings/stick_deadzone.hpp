#pragma once

// How much of a look stick's travel around the centre counts as no input.
//
// The port's own setting: a1.1.2 has no stick. The default is the tenth 3DAlpha
// always used, and at the default the answer is the raw reading unchanged.
//
// **A wide deadzone keeps its slow turns.** The travel left outside it is spread
// over the speeds from a tenth up, so leaving a 50% deadzone starts a slow turn
// rather than one at half speed.

namespace mc::settings {

// Percent of full deflection.
inline constexpr int kMinStickDeadzone = 0;
inline constexpr int kMaxStickDeadzone = 50;
inline constexpr int kDefaultStickDeadzone = 10;
inline constexpr int kStickDeadzoneStep = 5;

// Inside the range and to a whole step, for a value out of an edited file.
int clampStickDeadzone(int percent);

// One axis, -1..1 at full deflection, with the deadzone taken out and clamped to
// -1..1. `deadzone` is a fraction: the row's percentage over 100.
float applyStickDeadzone(float value, float deadzone);

}  // namespace mc::settings
