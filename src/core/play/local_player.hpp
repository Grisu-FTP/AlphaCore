#pragma once

// The player a multiplayer session reaches into, and no more of it than that:
// where a server's teleport lands and which way the player faces after it, and
// the inventory a server rewrites. `NetPlay` holds one of these rather than a
// `Game`, so a platform whose frame loop is not built around `Game` -- the 3DS
// keeps the body, the camera and the inventory in its own loop -- can hand it an
// adapter over what it has.
//
// Angles are a1.1.2 degrees, as everywhere in core/play (see camera.hpp).

#include "core/entity/player_body.hpp"
#include "core/item/inventory.hpp"

namespace mc::play {

class LocalPlayer {
public:
    virtual const entity::PlayerBody& body() const = 0;

    // **The server put the player here**: straight to the spot, dead stop, and
    // the render position snapped so the next frame does not draw the walk.
    virtual void teleportTo(double x, double feetY, double z) = 0;

    virtual float yaw() const = 0;
    virtual float pitch() const = 0;
    virtual void faceTowards(float yawDegrees, float pitchDegrees) = 0;

    // The one inventory there is, and the call that says it changed so the
    // hotbar redraws.
    virtual item::Inventory& editableInventory() = 0;
    virtual void noteInventoryEdited() = 0;

protected:
    // Never deleted through this interface; the owner deletes what it owns.
    ~LocalPlayer() = default;
};

}  // namespace mc::play
