#pragma once

// A `Camera` turned into matrices, for a renderer whose clip space is GL's
// (-w <= z <= w): row-major `Mat4`, clip = M * p. GX2 and GL both draw in it and
// the frustum is built against it (`ClipRange::NegativeOneToOne`); the 3DS has
// citro3d's own.
//
// Angles are a1.1.2's, in degrees: yaw 0 looks toward +Z (south) and grows
// clockwise seen from above, pitch is positive looking down. The look vector is
// `Entity.getLook`'s: (-sin yaw cos pitch, -sin pitch, cos yaw cos pitch).

#include "core/play/camera.hpp"
#include "core/util/math.hpp"

namespace mc::play {

Mat4 multiply(const Mat4& a, const Mat4& b);
Mat4 perspective(float fovYDegrees, float aspect, float nearPlane, float farPlane);

// The view from `eye` along a1.1.2's yaw/pitch. `eye` is in whatever space the
// caller draws in -- relative to the origin chunk for the world, zero for the
// sky, whose planes travel with the camera.
Mat4 lookView(Vec3 eye, float yawDegrees, float pitchDegrees);

// **The far plane for a render distance, in blocks.** The columns drawn fill a
// square `chunks` either side of the camera's own, so its corners are sqrt 2
// further away than its edges, and a plane at the edge's distance cut them off
// diagonally.
constexpr float farPlaneFor(int chunks)
{
    return float((chunks + 1) * 16) * 1.4143f;
}

// **`EntityRenderer.hurtCameraEffect`** -- the lean the world takes when the
// player is hit, and the slow roll it takes when they die. In the jar it is
// three `glRotatef` calls made *before* the camera's own pitch and yaw, and GL
// composes those left to right, so they end up outermost: an eye-space rotation
// applied after the view. Hence a matrix that premultiplies `lookView`.
//
//     if (health <= 0) glRotatef(40 - 8000 / (deathTime + partial + 200), 0, 0, 1);
//     glRotatef(-attackedAtYaw, 0, 1, 0);
//     glRotatef(-roll,          0, 0, 1);
//     glRotatef( attackedAtYaw, 0, 1, 0);
//
// The two `attackedAtYaw` turns are what make the lean point away from whatever
// did the hitting rather than always to the same side. The death roll is not
// turned by it and is a plain roll to one side; the two compose, because in the
// jar a player who dies to a hit is still inside that hit's `hurtTime`.
//
// Both angles arrive already negated for `Rz`, which is what `Game::camera`
// does -- the jar's two calls turn opposite ways.
Mat4 hurtCameraEffect(float deathRollDegrees, float rollDegrees, float attackedAtYaw);

// **`EntityRenderer.setupViewBobbing`** -- the walk's sway. In the jar it is
// `glTranslatef(sin(w*PI)*a*0.5, -|cos(w*PI)*a|, 0)`, a roll of `sin(w*PI)*a*3`,
// a pitch of `|cos(w*PI + 0.2)*a|*5` and a further pitch of `tilt`, made after
// the hurt lean and before the camera's own turn: an eye-space transform applied
// after the view, so it premultiplies `lookView` like `hurtCameraEffect` does.
// `walk` is the interpolated distance walked, `amplitude` the smoothed cameraYaw
// and `tilt` the smoothed cameraPitch.
Mat4 bobCameraEffect(float walk, float amplitude, float tilt);

// **Everything above that applies to `camera` this frame**, hurt lean outermost:
// the identity for a player standing still and unhurt. The view is
// `multiply(cameraEffects(c), lookView(...))`, and the hand wears it too --
// `renderHand` calls both effects again before it draws.
Mat4 cameraEffects(const Camera& camera);

}  // namespace mc::play
