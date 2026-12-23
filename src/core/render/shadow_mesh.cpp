// See shadow_mesh.hpp. `Render.renderShadow` transcribed.

#include "core/render/shadow_mesh.hpp"

#include "core/block/registry.hpp"
#include "core/render/draw_budget.hpp"
#include "core/world/daylight.hpp"

#include <cmath>

namespace mc::render {
namespace {

constexpr double kUnits = double(mesh::kDetailUnitsPerBlock);
constexpr double kLimit = 32000.0 / kUnits;

i16 toUnits(double blocks)
{
    const double units = blocks * kUnits;
    return i16(units >= 0.0 ? units + 0.5 : units - 0.5);
}

i16 uvUnits(double fraction)
{
    return i16(fraction * double(mesh::kUvUnitsPerAtlas) + 0.5);
}

i32 floorInt(double v)
{
    return i32(std::floor(v));
}

}  // namespace

float mobShadowSize(entity::MobType type)
{
    switch (type) {
    case entity::MobType::Pig:
    case entity::MobType::Sheep:
    case entity::MobType::Cow:
        return 0.7f;
    case entity::MobType::Chicken:
        return 0.3f;
    case entity::MobType::Slime:
        return 0.25f;
    case entity::MobType::Spider:
        return 1.0f;
    case entity::MobType::Zombie:
    case entity::MobType::Skeleton:
    case entity::MobType::Creeper:
        return 0.5f;
    }
    return 0.5f;
}

int buildShadow(const tick::TickWorld& world, const ShadowCaster& e, double cameraX,
                double cameraY, double cameraZ, double originX, double originY, double originZ,
                mesh::DetailVertex* out, int max)
{
    if (e.size <= 0.0f) {
        return 0;
    }
    // `b`: (1 - d / 256) * shadowOpaque, d being the squared distance to the camera.
    const double dx = e.x - cameraX, dy = e.y - cameraY, dz = e.z - cameraZ;
    const float opacity = float(1.0 - (dx * dx + dy * dy + dz * dz) / 256.0) * e.opaque;
    if (opacity <= 0.0f) {
        return 0;
    }

    const double size = double(e.size);
    const double cx = e.x;
    const double cy = e.y + double(e.centre);
    const double cz = e.z;
    const i32 x0 = floorInt(cx - size), x1 = floorInt(cx + size);
    const i32 y0 = floorInt(cy - size), y1 = floorInt(cy);
    const i32 z0 = floorInt(cz - size), z1 = floorInt(cz + size);

    // The part of each block inside the shadow's square.
    const double left = cx - size, right = cx + size;
    const double front = cz - size, back = cz + size;

    int written = 0;
    for (i32 x = x0; x <= x1; ++x) {
        for (int y = y0; y <= y1; ++y) {
            for (i32 z = z0; z <= z1; ++z) {
                const block::BlockId under = world.blockAt(x, y - 1, z);
                if (under == block::kAir || written + 4 > max) {
                    continue;
                }
                if (world.lightValue(x, y, z) <= 3 || !block::def(under).fullCube) {
                    continue;
                }
                // `(opacity - (centreY - top) / 2) * 0.5 * brightness`.
                double alpha = (double(opacity) - (cy - double(y)) / 2.0) * 0.5
                               * double(world::lightBrightness(world.lightValue(x, y, z)));
                if (alpha < 0.0) {
                    continue;
                }
                alpha = alpha > 1.0 ? 1.0 : alpha;

                const double bl = double(x) < left ? left : double(x);
                const double br = double(x + 1) > right ? right : double(x + 1);
                const double bf = double(z) < front ? front : double(z);
                const double bb = double(z + 1) > back ? back : double(z + 1);
                if (br <= bl || bb <= bf) {
                    continue;
                }

                const double rl = bl - originX, rr = br - originX;
                const double rf = bf - originZ, rb = bb - originZ;
                const double ry = double(y) + 0.015625 - originY;
                if (rl < -kLimit || rr > kLimit || rf < -kLimit || rb > kLimit || ry < -kLimit
                    || ry > kLimit) {
                    continue;
                }

                // (shadowCentre - edge) / (2 * size) + 0.5, the picture spanning the square.
                const i16 uL = uvUnits((cx - bl) / (2.0 * size) + 0.5);
                const i16 uR = uvUnits((cx - br) / (2.0 * size) + 0.5);
                const i16 vF = uvUnits((cz - bf) / (2.0 * size) + 0.5);
                const i16 vB = uvUnits((cz - bb) / (2.0 * size) + 0.5);
                const u8 a = u8(alpha * 255.0 + 0.5);

                const i16 yy = toUnits(ry);
                const i16 xl = toUnits(rl), xr = toUnits(rr);
                const i16 zf = toUnits(rf), zb = toUnits(rb);
                const auto put = [&](i16 vx, i16 vz, i16 u, i16 v) {
                    mesh::DetailVertex& vert = out[written++];
                    vert = {};
                    vert.x = vx;
                    vert.y = yy;
                    vert.z = vz;
                    vert.u = u;
                    vert.v = v;
                    vert.r = a;
                    vert.g = vert.b = 255;
                };
                // The jar's winding: (minX, minZ), (minX, maxZ), (maxX, maxZ), (maxX, minZ).
                put(xl, zf, uL, vF);
                put(xl, zb, uL, vB);
                put(xr, zb, uR, vB);
                put(xr, zf, uR, vF);
            }
        }
    }
    return written;
}

namespace {

// What `forEachCaster` hands each caster to. **A virtual call, and the visitors
// keep it out of line**: inlined, the whole of `buildShadow` was compiled into
// each of the eight pools' loops, 18 KB of code for a cache of 16.
class CasterVisitor {
public:
    virtual void operator()(const ShadowCaster& c) = 0;

protected:
    ~CasterVisitor() = default;
};

// **Every shadow-casting entity of the scene**, `RenderManager`'s order within
// each pool. The tally and the build both walk this, so they see the same
// casters at the same positions.
void forEachCaster(const ShadowScene& scene, float partial, CasterVisitor& visit)
{
    const double p = double(partial);

    if (scene.mobs != nullptr) {
        for (int i = 0; i < scene.mobs->count(); ++i) {
            const entity::Mob& m = (*scene.mobs)[i];
            if (!m.alive) {
                continue;
            }
            // A mob's yOffset is zero, so posY is its feet, and h_() is half its height.
            visit(ShadowCaster{m.body.renderX(partial), m.body.renderEyeY(partial),
                               m.body.renderZ(partial), m.body.height / 2.0f,
                               mobShadowSize(m.type), 1.0f});
        }
    }
    // **Two different bodies.** This console's own player is the jar's local
    // player: `posY` is the eye (yOffset 1.62) and `h_()` is half the 1.8 height,
    // so the centre sits 2.52 above the floor and flat ground gets nothing
    // (alpha goes negative); a low ceiling or a ledge does. A visitor is
    // `EntityOtherPlayerMP` (`nt`): yOffset 0, so `posY` is the feet, and it
    // overrides `h_()` to return 0, so the centre is the feet and the shadow
    // is full strength underfoot.
    if (scene.players != nullptr) {
        for (int i = 0; i < scene.players->playerCount(); ++i) {
            const net::RemotePlayer& pl = scene.players->player(i);
            if (pl.hidden) {
                continue;
            }
            visit(ShadowCaster{pl.renderX(partial), pl.renderY(partial), pl.renderZ(partial),
                               0.0f, kPlayerShadowSize, 1.0f});
        }
    }
    if (scene.self != nullptr) {
        const net::RemotePlayer& pl = *scene.self;
        visit(ShadowCaster{pl.renderX(partial), pl.renderY(partial) + double(entity::kEyeHeight),
                           pl.renderZ(partial), entity::kPlayerHeight / 2.0f, kPlayerShadowSize,
                           1.0f});
    }
    if (scene.items != nullptr) {
        for (int i = 0; i < scene.items->count(); ++i) {
            const entity::ItemEntity& e = (*scene.items)[i];
            if (!e.alive()) {
                continue;
            }
            visit(ShadowCaster{e.prevX + (e.x - e.prevX) * p, e.prevY + (e.y - e.prevY) * p,
                               e.prevZ + (e.z - e.prevZ) * p, 0.25f / 2.0f, kItemShadowSize,
                               kItemShadowOpaque});
        }
    }
    if (scene.fallingBlocks != nullptr) {
        for (int i = 0; i < scene.fallingBlocks->count(); ++i) {
            const entity::FallingBlock& e = (*scene.fallingBlocks)[i];
            if (!e.alive()) {
                continue;
            }
            visit(ShadowCaster{e.prevX + (e.x - e.prevX) * p, e.prevY + (e.y - e.prevY) * p,
                               e.prevZ + (e.z - e.prevZ) * p, 0.0f, kEntityShadowSize, 1.0f});
        }
    }
    if (scene.primedTnt != nullptr) {
        for (int i = 0; i < scene.primedTnt->count(); ++i) {
            const entity::PrimedTnt& e = (*scene.primedTnt)[i];
            if (!e.alive()) {
                continue;
            }
            visit(ShadowCaster{e.prevX + (e.x - e.prevX) * p, e.prevY + (e.y - e.prevY) * p,
                               e.prevZ + (e.z - e.prevZ) * p, 0.0f, kEntityShadowSize, 1.0f});
        }
    }
    if (scene.boats != nullptr) {
        for (int i = 0; i < scene.boats->count(); ++i) {
            const entity::Boat& e = (*scene.boats)[i];
            if (!e.alive) {
                continue;
            }
            visit(ShadowCaster{e.prevX + (e.x - e.prevX) * p, e.prevY + (e.y - e.prevY) * p,
                               e.prevZ + (e.z - e.prevZ) * p, 0.0f, kEntityShadowSize, 1.0f});
        }
    }
    if (scene.minecarts != nullptr) {
        for (int i = 0; i < scene.minecarts->count(); ++i) {
            const entity::Minecart& e = (*scene.minecarts)[i];
            if (!e.alive) {
                continue;
            }
            visit(ShadowCaster{e.prevX + (e.x - e.prevX) * p, e.prevY + (e.y - e.prevY) * p,
                               e.prevZ + (e.z - e.prevZ) * p, 0.0f, kEntityShadowSize, 1.0f});
        }
    }
}

// **At most what `buildShadow` can write for a caster**, without asking the
// world: four vertices for every cell of the box it visits. A shadow seldom
// fills its box -- a cell needs a cube under it and light over it -- so the
// budget is counted generously, which only matters once it is overrun.
int shadowCost(const ShadowCaster& e)
{
    const double size = double(e.size);
    const double cx = e.x;
    const double cy = e.y + double(e.centre);
    const double cz = e.z;
    const i32 nx = floorInt(cx + size) - floorInt(cx - size) + 1;
    const i32 ny = floorInt(cy) - floorInt(cy - size) + 1;
    const i32 nz = floorInt(cz + size) - floorInt(cz - size) + 1;
    return int(nx * ny * nz) * 4;
}

// One frame's camera and mesh origin, and whether a caster casts anything at
// all: `(1 - d/256) * opaque` must be above zero, so nothing past 16 blocks of
// the camera, and the frustum.
struct ShadowFrame {
    double cameraX, cameraY, cameraZ;
    double originX, originY, originZ;
    const EntityView* view;

    bool casts(const ShadowCaster& c) const
    {
        const double dx = c.x - cameraX, dy = c.y - cameraY, dz = c.z - cameraZ;
        if (float(1.0 - (dx * dx + dy * dy + dz * dz) / 256.0) * c.opaque <= 0.0f) {
            return false;
        }
        return canSee(view, c.x - originX, c.y - originY, c.z - originZ, double(c.size) + 2.0);
    }
};

// Adds up what the casters may cost, and **keeps the first of them**, so that
// an ordinary scene's pools are walked once and not twice.
class CasterTally final : public CasterVisitor {
public:
    static constexpr int kKept = 24;

    explicit CasterTally(const ShadowFrame& frame) : frame_(frame) {}

    [[gnu::noinline]] void operator()(const ShadowCaster& c) override
    {
        if (!frame_.casts(c)) {
            return;
        }
        tally.add(c.x - frame_.originX, c.y - frame_.originY, c.z - frame_.originZ,
                  shadowCost(c));
        if (casters < kKept) {
            kept[casters] = c;
        }
        ++casters;
    }

    DrawRingTally tally;
    int casters = 0;
    ShadowCaster kept[kKept];

private:
    const ShadowFrame& frame_;
};

class ShadowBuilder final : public CasterVisitor {
public:
    ShadowBuilder(const tick::TickWorld& world, const ShadowFrame& frame, DrawCutoff& cutoff,
                  mesh::DetailVertex* out, int max)
        : world_(world), frame_(frame), cutoff_(cutoff), out_(out), max_(max)
    {
    }

    [[gnu::noinline]] void operator()(const ShadowCaster& c) override
    {
        if (written < max_ && frame_.casts(c)) {
            build(c);
        }
    }

    // For a caster already known to cast.
    void build(const ShadowCaster& c)
    {
        if (written >= max_
            || !cutoff_.admit(c.x - frame_.originX, c.y - frame_.originY, c.z - frame_.originZ,
                              shadowCost(c))) {
            return;
        }
        written += buildShadow(world_, c, frame_.cameraX, frame_.cameraY, frame_.cameraZ,
                               frame_.originX, frame_.originY, frame_.originZ, out_ + written,
                               max_ - written);
    }

    int written = 0;

private:
    const tick::TickWorld& world_;
    const ShadowFrame& frame_;
    DrawCutoff& cutoff_;
    mesh::DetailVertex* out_;
    int max_;
};

}  // namespace

int buildShadows(const tick::TickWorld& world, const ShadowScene& scene, double cameraX,
                 double cameraY, double cameraZ, double originX, double originY, double originZ,
                 float partial, mesh::DetailVertex* out, int max, const EntityView* view)
{
    if (out == nullptr || max < 4) {
        return 0;
    }

    const ShadowFrame frame{cameraX, cameraY, cameraZ, originX, originY, originZ, view};

    // **Nearest first when the buffer cannot hold every shadow.** They used to
    // be taken in pool order until the buffer ran out -- mobs first -- so a
    // crowd near the camera put out the player's own shadow and every dropped
    // stack's, and which mob lost its shadow changed whenever the pool
    // reshuffled. See draw_budget.hpp.
    CasterTally tally(frame);
    forEachCaster(scene, partial, tally);
    if (tally.tally.total() == 0) {
        return 0;
    }
    DrawCutoff cutoff;
    cutoff.settle(tally.tally, max);

    ShadowBuilder builder(world, frame, cutoff, out, max);
    if (tally.casters <= CasterTally::kKept) {
        for (int i = 0; i < tally.casters; ++i) {
            builder.build(tally.kept[i]);
        }
    } else {
        forEachCaster(scene, partial, builder);
    }
    return builder.written;
}

}  // namespace mc::render
