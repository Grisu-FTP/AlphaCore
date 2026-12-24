// See landing.hpp. `EntityLiving.fall`, transcribed.

#include "core/entity/landing.hpp"

#include "core/block/registry.hpp"
#include "core/tick/tick_world.hpp"
#include "core/util/math_helper.hpp"

#include <cmath>

namespace mc::entity {

int fallDamage(float distance)
{
    return int(std::ceil(double(distance - kSafeFall)));
}

void playLandingThud(tick::TickWorld& world, double x, double posY, float yOffset, double z)
{
    const block::BlockId under =
        world.blockAt(MathHelper::floorDouble(x),
                      int(MathHelper::floorDouble(posY - 0.20000000298023224 - double(yOffset))),
                      MathHelper::floorDouble(z));
    if (under == block::kAir) {
        return;
    }
    const block::StepSound& step = block::stepSoundOf(under);
    if (!step.silent()) {
        world.playSoundAt(step.step, x, posY - double(yOffset), z, step.volume * 0.5f,
                          step.pitch * 0.75f);
    }
}

}  // namespace mc::entity
