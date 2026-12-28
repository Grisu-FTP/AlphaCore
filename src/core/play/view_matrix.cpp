// The camera's matrices. See view_matrix.hpp.

#include "core/play/view_matrix.hpp"

#include <cmath>

namespace mc::play {

Mat4 multiply(const Mat4& a, const Mat4& b)
{
    Mat4 r;
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j]
                        + a.m[i][3] * b.m[3][j];
        }
    }
    return r;
}

Mat4 perspective(float fovYDegrees, float aspect, float nearPlane, float farPlane)
{
    const float f = 1.0f / std::tan(fovYDegrees * (3.14159265358979f / 360.0f));
    Mat4 r;
    r.m[0][0] = f / aspect;
    r.m[1][1] = f;
    r.m[2][2] = (farPlane + nearPlane) / (nearPlane - farPlane);
    r.m[2][3] = 2.0f * farPlane * nearPlane / (nearPlane - farPlane);
    r.m[3][2] = -1.0f;
    return r;
}

Mat4 lookView(Vec3 eye, float yawDegrees, float pitchDegrees)
{
    constexpr float kDeg = 3.14159265358979f / 180.0f;
    const float sy = std::sin(yawDegrees * kDeg), cy = std::cos(yawDegrees * kDeg);
    const float sp = std::sin(pitchDegrees * kDeg), cp = std::cos(pitchDegrees * kDeg);
    const Vec3 f{-sy * cp, -sp, cy * cp};
    // right = normalize(f x up) with up = +Y, which is (-f.z, 0, f.x) / |.|;
    // |.| = cos pitch, so dividing it out leaves the yaw alone.
    const Vec3 r{-cy, 0.0f, -sy};
    const Vec3 u{r.y * f.z - r.z * f.y, r.z * f.x - r.x * f.z, r.x * f.y - r.y * f.x};
    Mat4 m;
    m.m[0][0] = r.x; m.m[0][1] = r.y; m.m[0][2] = r.z; m.m[0][3] = -dot(r, eye);
    m.m[1][0] = u.x; m.m[1][1] = u.y; m.m[1][2] = u.z; m.m[1][3] = -dot(u, eye);
    m.m[2][0] = -f.x; m.m[2][1] = -f.y; m.m[2][2] = -f.z; m.m[2][3] = dot(f, eye);
    m.m[3][3] = 1.0f;
    return m;
}

Mat4 hurtCameraEffect(float deathRollDegrees, float rollDegrees, float attackedAtYaw)
{
    constexpr float kDeg = 3.14159265358979f / 180.0f;
    const float sa = std::sin(attackedAtYaw * kDeg), ca = std::cos(attackedAtYaw * kDeg);
    const float sr = std::sin(-rollDegrees * kDeg), cr = std::cos(-rollDegrees * kDeg);

    // Ry(-a) * Rz(-roll) * Ry(a), multiplied out: the middle roll is what tilts,
    // the outer pair only choose the axis it tilts around.
    Mat4 ry;  // Ry(a)
    ry.m[0][0] = ca;  ry.m[0][2] = sa;
    ry.m[1][1] = 1.0f;
    ry.m[2][0] = -sa; ry.m[2][2] = ca;
    ry.m[3][3] = 1.0f;

    Mat4 rz;  // Rz(-roll)
    rz.m[0][0] = cr; rz.m[0][1] = -sr;
    rz.m[1][0] = sr; rz.m[1][1] = cr;
    rz.m[2][2] = 1.0f;
    rz.m[3][3] = 1.0f;

    Mat4 ryInverse;  // Ry(-a)
    ryInverse.m[0][0] = ca;  ryInverse.m[0][2] = -sa;
    ryInverse.m[1][1] = 1.0f;
    ryInverse.m[2][0] = sa;  ryInverse.m[2][2] = ca;
    ryInverse.m[3][3] = 1.0f;

    Mat4 hurt = multiply(ryInverse, multiply(rz, ry));
    if (deathRollDegrees == 0.0f) {
        return hurt;
    }
    const float sd = std::sin(-deathRollDegrees * kDeg), cd = std::cos(-deathRollDegrees * kDeg);
    Mat4 death;
    death.m[0][0] = cd; death.m[0][1] = -sd;
    death.m[1][0] = sd; death.m[1][1] = cd;
    death.m[2][2] = 1.0f;
    death.m[3][3] = 1.0f;
    // The jar makes the death turn first, so it is the outer one.
    return multiply(death, hurt);
}

Mat4 bobCameraEffect(float walk, float amplitude, float tilt)
{
    constexpr float kPi = 3.14159265358979f;
    constexpr float kDeg = kPi / 180.0f;
    const float tx = std::sin(walk * kPi) * amplitude * 0.5f;
    const float ty = -std::fabs(std::cos(walk * kPi) * amplitude);
    const float roll = std::sin(walk * kPi) * amplitude * 3.0f * kDeg;
    const float pitch = std::fabs(std::cos(walk * kPi + 0.2f) * amplitude) * 5.0f * kDeg + tilt * kDeg;
    const float cr = std::cos(roll), sr = std::sin(roll);
    const float cp = std::cos(pitch), sp = std::sin(pitch);

    // T * Rz(roll) * Rx(pitch), multiplied out.
    Mat4 m;
    m.m[0][0] = cr;  m.m[0][1] = -sr * cp; m.m[0][2] = sr * sp;  m.m[0][3] = tx;
    m.m[1][0] = sr;  m.m[1][1] = cr * cp;  m.m[1][2] = -cr * sp; m.m[1][3] = ty;
    m.m[2][0] = 0.0f; m.m[2][1] = sp;      m.m[2][2] = cp;       m.m[2][3] = 0.0f;
    m.m[3][3] = 1.0f;
    return m;
}

Mat4 cameraEffects(const Camera& camera)
{
    Mat4 effect = Mat4::identity();
    // **The end of the bobbing is cut off.** It fades by two fifths a tick and would take ten
    // seconds to reach zero, long after it moves nothing anybody can see -- and a camera
    // that is not exactly still is one whose visible sections are searched every frame
    // (`ChunkRenderer::beginFrame`). It is in blocks and in degrees times a few.
    constexpr float kNoBob = 1.0e-6f;
    if (std::fabs(camera.bobAmplitude) > kNoBob || std::fabs(camera.bobTilt) > kNoBob) {
        effect = bobCameraEffect(camera.bobWalk, camera.bobAmplitude, camera.bobTilt);
    }
    if (camera.deathRoll != 0.0f || camera.hurtRoll != 0.0f) {
        effect = multiply(hurtCameraEffect(camera.deathRoll, camera.hurtRoll, camera.hurtYaw),
                          effect);
    }
    return effect;
}

}  // namespace mc::play
