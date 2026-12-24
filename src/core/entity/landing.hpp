#pragma once

// **`EntityLiving.fall`**, in the two halves the player and the mobs share: what
// a landing costs, and the thud off the block that was landed on. The body
// reports the distance as `PlayerBody::landedFall`; who has the health to pay
// for it is the caller's.

#include "core/util/types.hpp"

namespace mc::tick {
class TickWorld;
}

namespace mc::entity {

// Three blocks are free.
inline constexpr float kSafeFall = 3.0f;

// `(int) Math.ceil(distance - 3.0F)`, the subtraction in float; zero or less is
// a landing that costs nothing and makes no sound.
int fallDamage(float distance);

// The landed-on block's step sound, at half its volume and three quarters of its
// pitch. **Called after the hit**, which can move a dying player's `yOffset`.
void playLandingThud(tick::TickWorld& world, double x, double posY, float yOffset, double z);

}  // namespace mc::entity
