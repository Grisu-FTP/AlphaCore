#pragma once

// **What the host sees through its player's eyes, once a frame**, for a console
// that draws the same world from its own copy (core/net/pad_screen.hpp): where
// the camera is, what is in the hand, what is aimed at and being dug, and what
// lies over the view. The world itself is not here; it comes as a guest's does.
//
// One datagram, never resent: the next is a frame away. `ViewPath` makes a
// smooth camera out of datagrams that come when they come.

#include "core/play/camera.hpp"
#include "core/util/aabb.hpp"
#include "core/util/types.hpp"

#include <vector>

namespace mc::net {

struct ViewState {
    // The host's clock in microseconds, wrapping. Only differences mean anything.
    u32 stampUs = 0;

    // **Whose eyes**: that player's entity id. The host's own unless somebody else on
    // its console is the one who is watched.
    i32 self = 1;

    play::Camera camera;
    bool thirdPerson = false;
    // The world stands still: a menu in single player.
    bool paused = false;

    i64 worldTime = 0;
    float partial = 0.0f;
    u8 fogMedium = 0;  // `world::FogMedium`
    float fogBrightness = 1.0f;

    // Where the player stands, for the light in a hand and the needle of a
    // compass.
    double feetX = 0.0, feetY = 0.0, feetZ = 0.0;

    // **The player's own body, seen from outside** (`thirdPerson`): how it is turned
    // and how far its limbs are into their swing. Frame by frame with the camera,
    // or the two part whenever the player turns. What it wears and holds is the
    // world's to say.
    float bodyYaw = 0.0f, headYaw = 0.0f, headPitch = 0.0f;
    float limbSwing = 0.0f, limbAmount = 0.0f, armSwing = 0.0f;

    bool handShown = false;
    i32 handItem = 0;
    float handEquipped = 0.0f;
    float handSwing = 0.0f;

    bool selected = false;
    AABB selection;

    // -1 for none. The block is looked up where it is drawn.
    int crack = -1;
    i32 crackX = 0;
    int crackY = 0;
    i32 crackZ = 0;

    bool burning = false;
    bool underwater = false;
    u8 waterLight = 0xFF;
    int insideTile = -1;

    // The figure in the inventory, which is a model and so no part of the GUI's
    // quads. GUI pixels of the list it belongs to.
    bool doll = false;
    i16 dollX = 0, dollY = 0;  // the window's corner
    float dollBodyYaw = 0.0f, dollHeadYaw = 0.0f, dollHeadPitch = 0.0f, dollTilt = 0.0f;
    i8 dollArmour[4] = {-1, -1, -1, -1};
};

void encode(const ViewState& value, std::vector<u8>* out);
// False when it is short or says something that cannot be drawn.
bool decode(const u8* body, usize size, ViewState* out);

// **Where the camera is right now, and the body in front of it**, between the samples that have come and, for
// a moment, past the newest. Drawing the newest as it is would stand still for a
// frame and then jump two whenever the two consoles' frames drift past each
// other.
class ViewPath {
public:
    void reset();
    void add(const ViewState& state, u32 nowUs);
    bool any() const { return count_ > 0; }
    const ViewState& newest() const { return samples_[count_ - 1]; }
    // The newest, with the camera, the feet and the body as they are now.
    ViewState at(u32 nowUs) const;
    play::Camera camera(u32 nowUs) const { return at(nowUs).camera; }

    // Behind the quickest sample by this much, which is about where half of them
    // come before they are needed and half after.
    static constexpr i32 kBehindUs = 8000;
    // Past the newest by at most this; then it waits.
    static constexpr i32 kAheadUs = 25000;

private:
    static constexpr int kSamples = 4;
    ViewState samples_[kSamples];
    int count_ = 0;
    // Our clock less the host's, by the quickest sample of late.
    u32 offsetUs_ = 0;
    u32 offsetAtUs_ = 0;
};

}  // namespace mc::net
