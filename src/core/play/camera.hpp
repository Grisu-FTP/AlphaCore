#pragma once

// Where the player's eye is this frame and which way it looks, as the session
// hands it to a renderer and to the network: plain numbers, no matrices. A
// platform's renderer turns it into a view (the Switch's and the Wii U's
// `view.hpp`); `HostPlay` and `NetPlay` read its position and angles.
//
// **Angles are a1.1.2 degrees**: yaw 0 looks along +z and grows clockwise seen
// from above, pitch is positive looking down -- the numbers protocol 2 carries
// and `EntityPlayer` stores, so nothing converts on the way to the wire.

namespace mc::play {

struct Camera {
    double x = 0.0, y = 0.0, z = 0.0;  // eye position, world blocks
    float yaw = 0.0f;                  // a1.1.2 degrees
    float pitch = 0.0f;
    // `EntityRenderer.hurtCameraEffect`: the roll a dying player's view takes,
    // and how far a hit leans the view and around which way. All zero for a
    // player nothing has touched. The two are independent and both apply
    // during the first ticks of a death, as they do in the jar.
    float deathRoll = 0.0f;
    float hurtRoll = 0.0f;
    float hurtYaw = 0.0f;
    // `setupViewBobbing`'s three inputs; both amplitudes zero is no bob.
    float bobWalk = 0.0f;
    float bobAmplitude = 0.0f;
    float bobTilt = 0.0f;
    // `EntityRenderer.d(F)`: 70, 60 with the head in water, widened toward a
    // pinch by death. Zero means "use the renderer's configured FOV".
    float fovDegrees = 0.0f;
};

}  // namespace mc::play
