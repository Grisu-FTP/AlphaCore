#pragma once

// **The tiles that move**: fire, water and lava in the terrain sheet, and the compass in
// the item sheet. The simulations are `texture_fx.hpp`, `fluid_fx.hpp` and
// `compass_fx.hpp`; this steps them and says which tiles to upload.
//
// `RenderEngine.updateDynamicTextures` steps every `TextureFX` once a *frame*. These are
// stepped once a **tick**, so that a console at 30 frames a second and one at 60 show the
// same fire, and it stands still with a paused world. Before the draw, never inside it:
// the GPU samples these texels for every chunk.
//
// Large (about 24 KB of fields): keep them on the heap, a 3DS's stack is 32 KB.

#include "core/diag/section_timer.hpp"
#include "core/texture/compass_fx.hpp"
#include "core/texture/fluid_fx.hpp"
#include "core/texture/texture_fx.hpp"
#include "core/util/types.hpp"

#include <vector>

namespace mc::texture {

class AnimatedTerrain {
public:
    // Steps `ticks` ticks and calls `push(tile, texels, across)` for each run of tiles that
    // then shows another picture: 16 x 16 RGBA, the same in each of the `across` tiles side
    // by side. A flowing fluid is two rows of two. Nothing for no ticks.
    template <typename Push>
    void tick(int ticks, Push&& push)
    {
        if (ticks <= 0) {
            return;
        }
        if (flames_.present()) {
            MC_SECTION("app.fxFlames");
            flames_.tick(ticks);
            for (int i = 0; i < kFlameCount; ++i) {
                if (flames_.tile(i) >= 0) {
                    push(flames_.tile(i), flames_.texels(i), 1);
                }
            }
        }
        if (fluids_.present()) {
            MC_SECTION("app.fxFluids");
            fluids_.tick(ticks);
            for (int i = 0; i < fluids_.writeCount(); ++i) {
                push(fluids_.tile(i), fluids_.texels(i), fluids_.across(i));
            }
        }
    }

private:
    FlameAnimation flames_;
    FluidAnimation fluids_;
};

// One player's compass: each has a needle of their own.
class AnimatedCompass {
public:
    AnimatedCompass() : tile_(compassTile()) {}

    // The tile of the item sheet, -1 when this version has no compass.
    int tile() const { return tile_; }
    const u8* texels() const { return compass_.texels(); }

    // **The pack's own face**, which the needle is drawn over: `items` is its item sheet.
    // The next tick then reports a change. A sheet of the wrong size is ignored.
    void setFace(const std::vector<u8>& items);

    // Every step is taken, so that dropped frames do not slow the spring. True when a texel
    // moved, which is when to upload: the spring goes on long after the needle looks still.
    bool tick(int ticks, i32 spawnX, i32 spawnZ, double x, double z, float yaw);

private:
    CompassTexture compass_;
    int tile_ = -1;
};

}  // namespace mc::texture
