// The host's view, frame by frame. See view_state.hpp.

#include "core/net/view_state.hpp"

#include "core/net/wire.hpp"

#include <cmath>

namespace mc::net {

namespace {

constexpr u16 kThirdPerson = 1 << 0;
constexpr u16 kPaused = 1 << 1;
constexpr u16 kHand = 1 << 2;
constexpr u16 kSelected = 1 << 3;
constexpr u16 kCrack = 1 << 4;
constexpr u16 kBurning = 1 << 5;
constexpr u16 kUnderwater = 1 << 6;
constexpr u16 kDoll = 1 << 7;

// Further than any player goes, and still exact in a float's chunk arithmetic.
constexpr double kFarthest = 3.2e7;
// A step this long between two samples is a teleport and not a walk.
constexpr double kJump = 4.0;

bool sane(double v)
{
    return std::isfinite(v) && std::fabs(v) < kFarthest;
}

bool sane(float v)
{
    return std::isfinite(v) && std::fabs(v) < 1.0e7f;
}

float blend(float a, float b, float t)
{
    return a + (b - a) * t;
}

// The short way round.
float blendTurn(float a, float b, float t)
{
    const float d = std::remainder(b - a, 360.0f);
    return a + d * t;
}

}  // namespace

void encode(const ViewState& v, std::vector<u8>* out)
{
    out->clear();
    ByteWriter w(out);
    const u16 flags =
        u16((v.thirdPerson ? kThirdPerson : 0) | (v.paused ? kPaused : 0)
            | (v.handShown ? kHand : 0) | (v.selected ? kSelected : 0)
            | (v.crack >= 0 ? kCrack : 0) | (v.burning ? kBurning : 0)
            | (v.underwater ? kUnderwater : 0) | (v.doll ? kDoll : 0));
    w.putI16(i16(flags));
    w.putI32(i32(v.stampUs));
    w.putI32(v.self);
    w.putF64(v.camera.x);
    w.putF64(v.camera.y);
    w.putF64(v.camera.z);
    for (const float f : {v.camera.yaw, v.camera.pitch, v.camera.deathRoll, v.camera.hurtRoll,
                          v.camera.hurtYaw, v.camera.bobWalk, v.camera.bobAmplitude,
                          v.camera.bobTilt, v.camera.fovDegrees, v.partial, v.fogBrightness}) {
        w.putF32(f);
    }
    w.putI64(v.worldTime);
    w.putU8(v.fogMedium);
    w.putF64(v.feetX);
    w.putF64(v.feetY);
    w.putF64(v.feetZ);
    w.putI16(i16(v.insideTile));
    if (v.thirdPerson) {
        for (const float f : {v.bodyYaw, v.headYaw, v.headPitch, v.limbSwing, v.limbAmount,
                              v.armSwing}) {
            w.putF32(f);
        }
    }
    if (v.handShown) {
        w.putI32(v.handItem);
        w.putF32(v.handEquipped);
        w.putF32(v.handSwing);
    }
    if (v.selected) {
        w.putF64(v.selection.minX);
        w.putF64(v.selection.minY);
        w.putF64(v.selection.minZ);
        w.putF64(v.selection.maxX);
        w.putF64(v.selection.maxY);
        w.putF64(v.selection.maxZ);
    }
    if (v.crack >= 0) {
        w.putU8(u8(v.crack));
        w.putI32(v.crackX);
        w.putU8(u8(v.crackY));
        w.putI32(v.crackZ);
    }
    if (v.underwater) {
        w.putU8(v.waterLight);
    }
    if (v.doll) {
        w.putI16(v.dollX);
        w.putI16(v.dollY);
        w.putF32(v.dollBodyYaw);
        w.putF32(v.dollHeadYaw);
        w.putF32(v.dollHeadPitch);
        w.putF32(v.dollTilt);
        for (const i8 piece : v.dollArmour) {
            w.putU8(u8(piece));
        }
    }
}

bool decode(const u8* body, usize size, ViewState* out)
{
    ByteReader in(body, size);
    ViewState v;
    i16 flags = 0, inside = 0;
    i32 stamp = 0;
    if (!in.getI16(&flags) || !in.getI32(&stamp) || !in.getI32(&v.self)
        || !in.getF64(&v.camera.x)
        || !in.getF64(&v.camera.y) || !in.getF64(&v.camera.z)) {
        return false;
    }
    for (float* f : {&v.camera.yaw, &v.camera.pitch, &v.camera.deathRoll, &v.camera.hurtRoll,
                     &v.camera.hurtYaw, &v.camera.bobWalk, &v.camera.bobAmplitude,
                     &v.camera.bobTilt, &v.camera.fovDegrees, &v.partial, &v.fogBrightness}) {
        if (!in.getF32(f) || !sane(*f)) {
            return false;
        }
    }
    if (!in.getI64(&v.worldTime) || !in.getU8(&v.fogMedium) || !in.getF64(&v.feetX)
        || !in.getF64(&v.feetY) || !in.getF64(&v.feetZ) || !in.getI16(&inside)
        || !sane(v.camera.x) || !sane(v.camera.y) || !sane(v.camera.z) || !sane(v.feetX)
        || !sane(v.feetY) || !sane(v.feetZ)) {
        return false;
    }
    v.stampUs = u32(stamp);
    v.insideTile = inside;
    v.thirdPerson = (flags & kThirdPerson) != 0;
    v.paused = (flags & kPaused) != 0;
    v.burning = (flags & kBurning) != 0;
    if (v.thirdPerson) {
        for (float* f : {&v.bodyYaw, &v.headYaw, &v.headPitch, &v.limbSwing, &v.limbAmount,
                         &v.armSwing}) {
            if (!in.getF32(f) || !sane(*f)) {
                return false;
            }
        }
    }
    if ((flags & kHand) != 0) {
        v.handShown = true;
        if (!in.getI32(&v.handItem) || !in.getF32(&v.handEquipped) || !in.getF32(&v.handSwing)
            || !sane(v.handEquipped) || !sane(v.handSwing)) {
            return false;
        }
    }
    if ((flags & kSelected) != 0) {
        v.selected = true;
        for (double* d : {&v.selection.minX, &v.selection.minY, &v.selection.minZ,
                          &v.selection.maxX, &v.selection.maxY, &v.selection.maxZ}) {
            if (!in.getF64(d) || !sane(*d)) {
                return false;
            }
        }
    }
    if ((flags & kCrack) != 0) {
        u8 stage = 0, y = 0;
        if (!in.getU8(&stage) || !in.getI32(&v.crackX) || !in.getU8(&y) || !in.getI32(&v.crackZ)
            || stage > 9) {
            return false;
        }
        v.crack = stage;
        v.crackY = y;
    }
    if ((flags & kUnderwater) != 0) {
        v.underwater = true;
        if (!in.getU8(&v.waterLight)) {
            return false;
        }
    }
    if ((flags & kDoll) != 0) {
        v.doll = true;
        if (!in.getI16(&v.dollX) || !in.getI16(&v.dollY)) {
            return false;
        }
        for (float* f : {&v.dollBodyYaw, &v.dollHeadYaw, &v.dollHeadPitch, &v.dollTilt}) {
            if (!in.getF32(f) || !sane(*f)) {
                return false;
            }
        }
        for (i8& piece : v.dollArmour) {
            if (!in.getI8(&piece)) {
                return false;
            }
        }
    }
    *out = v;
    return true;
}

// ---------------------------------------------------------------------------

void ViewPath::reset()
{
    count_ = 0;
}

void ViewPath::add(const ViewState& state, u32 nowUs)
{
    if (count_ > 0 && i32(state.stampUs - newest().stampUs) <= 0) {
        // Late, and the one after it has been drawn already. Far behind is a
        // host that started over.
        if (i32(newest().stampUs - state.stampUs) < 1000000) {
            return;
        }
        count_ = 0;
    }
    const u32 offset = nowUs - state.stampUs;
    if (count_ == 0) {
        offsetUs_ = offset;
    } else {
        // **Up slowly, down at once**: a late sample says nothing, but the two
        // clocks do run apart.
        const u32 relaxed = offsetUs_ + (nowUs - offsetAtUs_) / 1000;
        offsetUs_ = i32(offset - relaxed) < 0 ? offset : relaxed;
    }
    offsetAtUs_ = nowUs;
    if (count_ == kSamples) {
        for (int i = 1; i < kSamples; ++i) {
            samples_[i - 1] = samples_[i];
        }
        --count_;
    }
    samples_[count_++] = state;
}

ViewState ViewPath::at(u32 nowUs) const
{
    if (count_ == 0) {
        return ViewState{};
    }
    const ViewState& last = newest();
    if (count_ == 1) {
        return last;
    }
    const u32 at = nowUs - offsetUs_ - u32(kBehindUs);
    int i = count_ - 2;
    while (i > 0 && i32(at - samples_[i].stampUs) < 0) {
        --i;
    }
    const ViewState& a = samples_[i];
    const ViewState& b = samples_[i + 1];
    const i32 span = i32(b.stampUs - a.stampUs);
    i32 into = i32(at - a.stampUs);
    if (into > span + kAheadUs) {
        into = span + kAheadUs;
    }
    if (into < 0) {
        into = 0;
    }
    const double dx = b.camera.x - a.camera.x;
    const double dy = b.camera.y - a.camera.y;
    const double dz = b.camera.z - a.camera.z;
    if (a.thirdPerson != b.thirdPerson || dx * dx + dy * dy + dz * dz > kJump * kJump) {
        return last;
    }
    // A second between two samples was a pause, and not a slow walk to go on with.
    if (into > span && span > 100000) {
        into = span;
    }
    const float t = float(into) / float(span);
    ViewState out = last;
    play::Camera& c = out.camera;
    c = b.camera;
    c.x = a.camera.x + dx * double(t);
    c.y = a.camera.y + dy * double(t);
    c.z = a.camera.z + dz * double(t);
    c.yaw = blendTurn(a.camera.yaw, b.camera.yaw, t);
    c.pitch = blend(a.camera.pitch, b.camera.pitch, t);
    c.pitch = c.pitch > 90.0f ? 90.0f : (c.pitch < -90.0f ? -90.0f : c.pitch);
    c.bobWalk = blend(a.camera.bobWalk, b.camera.bobWalk, t);
    // **Out of the same two samples as the camera.** A body from the newest one
    // runs round the camera whenever the player turns.
    out.feetX = a.feetX + (b.feetX - a.feetX) * double(t);
    out.feetY = a.feetY + (b.feetY - a.feetY) * double(t);
    out.feetZ = a.feetZ + (b.feetZ - a.feetZ) * double(t);
    out.bodyYaw = blendTurn(a.bodyYaw, b.bodyYaw, t);
    out.headYaw = blendTurn(a.headYaw, b.headYaw, t);
    out.headPitch = blend(a.headPitch, b.headPitch, t);
    out.limbSwing = blend(a.limbSwing, b.limbSwing, t);
    out.limbAmount = blend(a.limbAmount, b.limbAmount, t);
    return out;
}

}  // namespace mc::net
