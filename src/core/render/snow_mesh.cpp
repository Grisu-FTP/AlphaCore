// See snow_mesh.hpp. `EntityRenderer.renderSnow` (iq.h) transcribed.

#include "core/render/snow_mesh.hpp"

#include "core/util/java_random.hpp"
#include "core/world/daylight.hpp"

#include <cmath>

namespace mc::render {
namespace {

constexpr double kUnits = double(mesh::kDetailUnitsPerBlock);

i16 toUnits(double blocks)
{
    const double units = blocks * kUnits;
    return i16(units >= 0.0 ? units + 0.5 : units - 0.5);
}

i32 floorInt(double v)
{
    return i32(std::floor(v));
}

// One column's two planes, as `buildSnow` places them.
struct Column {
    double x, z;    // the cell's corner, from the origin
    double y0, y1;  // the planes' ends, from the origin
    float u0;       // the texture at the planes' first edge, in 0..1
    float v0;       // and at y0, in 0..1
    u8 grey, alpha;
};

// A frustum plane met by one of the column's: `across * s + up * y + rest` is not
// negative where the point s along the plane and y up it can be seen.
struct SeenLine {
    float across, up, rest;
};

// The same in whole numbers: s and y in detail units, the slopes in 1/4096.
struct CutLine {
    i32 across, up, rest;
};

i32 roundToInt(float v)
{
    return i32(v >= 0.0f ? v + 0.5f : v - 0.5f);
}

// Each flake of the column as a quad of its own, with one texel's coordinates at
// all four corners. The same flakes in the same places as the sheet shows, and
// none of the nothing between them. Flakes off the screen are left out, because
// most of a near column is beside it. Returns the vertices written, or -1 when
// they do not fit in `room`.
//
// **In whole numbers past the set-up**, which a texel's size allows: it is 8
// detail units across and 16 up. There are thousands of these a frame, and in
// floating point they took a New 3DS 3 ms.
int buildFlakes(const Column& column, const SnowView& view, mesh::DetailVertex* out, int room)
{
    constexpr i32 kBlock = mesh::kDetailUnitsPerBlock;
    constexpr i32 kSheetWide = kBlock / 2;  // two of the texture to a block along the plane
    constexpr i32 kSheetTall = kBlock * 4;  // and one to four blocks up it
    constexpr i32 kWide = kSheetWide / texture::kSnowSheetWidth;
    constexpr i32 kTall = kSheetTall / texture::kSnowSheetHeight;
    static_assert(kWide * texture::kSnowSheetWidth == kSheetWide
                      && kTall * texture::kSnowSheetHeight == kSheetTall,
                  "a flake is a whole number of units");
    constexpr int kUvAcross = int(kSnowUvUnitsPerTexture) / texture::kSnowSheetWidth;
    constexpr int kUvUp = int(kSnowUvUnitsPerTexture) / texture::kSnowSheetHeight;
    // To spare round the screen's edge, in blocks: the walk's sway and, in stereo,
    // an eye's step to the side, neither of which the frustum has in it.
    constexpr float kSlack = 0.35f;
    constexpr float kSlope = 4096.0f;

    const std::vector<texture::SnowFlake>& flakes = *view.flakes;
    const i32 columnX = i32(column.x * kUnits);
    const i32 floorY = i32(column.y0 * kUnits);
    const i32 roofY = i32(column.y1 * kUnits);
    const i32 shiftAcross = roundToInt(column.u0 * float(kSheetWide));
    const i32 sheetY = floorY - roundToInt(column.v0 * float(kSheetTall));
    int count = 0;

    mesh::DetailVertex low = {};
    low.r = column.grey;
    low.g = column.grey;
    low.b = column.grey;
    low.light = column.alpha;

    for (int plane = 0; plane < 2; ++plane) {
        const float slant = plane == 0 ? 1.0f : -1.0f;
        const double z0 = column.z + (plane == 0 ? 0.0 : 1.0);
        const i32 cornerZ = i32(z0 * kUnits);

        // Which part of this plane the screen can show.
        float seen0 = float(column.y0);
        float seen1 = float(column.y1);
        SeenLine lines[Frustum::kPlaneCount];
        const int lineCount = view.frustum != nullptr ? Frustum::kPlaneCount : 0;
        const float toX = float(view.originX - double(view.frustumChunkX) * 16.0 + column.x);
        const float toY = float(view.originY);
        const float toZ = float(view.originZ - double(view.frustumChunkZ) * 16.0 + z0);
        for (int i = 0; i < lineCount; ++i) {
            const Plane& p = view.frustum->plane(i);
            const float size = std::fabs(p.nx) + std::fabs(p.ny) + std::fabs(p.nz);
            const float scale = size > 0.0f ? 1.0f / size : 1.0f;
            SeenLine& line = lines[i];
            line.across = (p.nx + p.nz * slant) * scale;
            line.up = p.ny * scale;
            line.rest = p.distanceTo(toX, toY, toZ) * scale + kSlack;
            const float best = line.rest + (line.across > 0.0f ? line.across : 0.0f);
            if (line.up > 1e-4f) {
                seen0 = std::fmax(seen0, -best / line.up);
            } else if (line.up < -1e-4f) {
                seen1 = std::fmin(seen1, -best / line.up);
            } else if (best < 0.0f) {
                seen1 = seen0;
            }
        }
        if (seen1 <= seen0) {
            continue;
        }
        // Only the planes that cut the part left: usually one or two of the six.
        // What does not cut it may be too far off for whole numbers.
        CutLine cuts[Frustum::kPlaneCount];
        int cutCount = 0;
        for (int i = 0; i < lineCount; ++i) {
            const SeenLine& line = lines[i];
            const float worst = line.rest + (line.across < 0.0f ? line.across : 0.0f)
                                + line.up * (line.up > 0.0f ? seen0 - 1.0f : seen1);
            if (worst < 0.0f) {
                cuts[cutCount++] = {roundToInt(line.across * kSlope),
                                    roundToInt(line.up * kSlope),
                                    roundToInt(line.rest * kSlope * float(kBlock))};
            }
        }

        const i32 seenLow = i32(seen0 * float(kBlock));
        const i32 seenHigh = i32(seen1 * float(kBlock));
        // From the repeat of the sheet that `seenLow` is in: never below the first,
        // which starts at or under the floor.
        for (i32 repeatY = sheetY + (((seenLow - sheetY) / kSheetTall) * kSheetTall);
             repeatY < seenHigh; repeatY += kSheetTall) {
            for (const texture::SnowFlake& flake : flakes) {
                const i32 y = repeatY + i32(flake.y) * kTall;
                if (y >= seenHigh) {
                    break;  // the list runs up the column
                }
                if (y + kTall <= seenLow) {
                    continue;
                }
                const i32 bottom = y < floorY ? floorY : y;
                low.y = i16(bottom);
                low.u = i16(int(flake.x) * kUvAcross + kUvAcross / 2);
                low.v = i16(int(flake.y) * kUvUp + kUvUp / 2);
                mesh::DetailVertex high = low;
                high.y = i16(y + kTall > roofY ? roofY : y + kTall);

                // What of the planes depends on the height is the same for the
                // two or three places this flake has along the block.
                i32 rests[Frustum::kPlaneCount];
                for (int i = 0; i < cutCount; ++i) {
                    rests[i] = cuts[i].up * bottom + cuts[i].rest;
                }

                i32 place = i32(flake.x) * kWide - shiftAcross;
                if (place + kWide <= 0) {
                    place += kSheetWide;
                }
                for (; place < kBlock; place += kSheetWide) {
                    const i32 from = place < 0 ? 0 : place;
                    const i32 to = place + kWide > kBlock ? kBlock : place + kWide;
                    bool seen = true;
                    for (int i = 0; i < cutCount && seen; ++i) {
                        seen = cuts[i].across * from + rests[i] >= 0;
                    }
                    if (!seen) {
                        continue;
                    }
                    if (count + 4 > room) {
                        return -1;
                    }
                    const i16 x0 = i16(columnX + from);
                    const i16 x1 = i16(columnX + to);
                    const i16 zFrom = i16(plane == 0 ? cornerZ + from : cornerZ - from);
                    const i16 zTo = i16(plane == 0 ? cornerZ + to : cornerZ - to);
                    mesh::DetailVertex* quad = out + count;
                    quad[0] = low;
                    quad[0].x = x0;
                    quad[0].z = zFrom;
                    quad[1] = low;
                    quad[1].x = x1;
                    quad[1].z = zTo;
                    quad[2] = high;
                    quad[2].x = x1;
                    quad[2].z = zTo;
                    quad[3] = high;
                    quad[3].x = x0;
                    quad[3].z = zFrom;
                    count += 4;
                }
            }
        }
    }
    return count;
}

}  // namespace

int buildSnow(const tick::TickWorld& world, const SnowView& view, mesh::DetailVertex* out, int max)
{
    if (!world.snowCovered()) {
        return 0;
    }

    const i32 ex = floorInt(view.posX);
    const int ey = int(floorInt(view.posY));
    const i32 ez = floorInt(view.posZ);
    const int radius = view.radius < kSnowRadius ? view.radius : kSnowRadius;
    const double frustumX = double(view.frustumChunkX) * 16.0;
    const double frustumZ = double(view.frustumChunkZ) * 16.0;
    constexpr float kScale = 2.0f;  // the jar's local `f20`

    JavaRandom random;
    int count = 0;
    const bool haveFlakes = view.flakes != nullptr && !view.flakes->empty()
                            && max >= kSnowMaxVertices + kSnowFlakeVertices;
    int flakeRoom = haveFlakes ? kSnowFlakeVertices : 0;
    for (i32 px = ex - radius; px <= ex + radius; ++px) {
        for (i32 pz = ez - radius; pz <= ez + radius; ++pz) {
            if (count + 8 > max) {
                return count;
            }
            // The two cheap questions first: most columns are behind the player or
            // out at the faded edge, and finding the ground is the dear part.
            const double dx = double(float(px) + 0.5f) - view.posX;
            const double dz = double(float(pz) + 0.5f) - view.posZ;
            const float dist = float(std::sqrt(dx * dx + dz * dz)) / float(radius);
            const float alpha = (1.0f - dist * dist) * 0.7f;
            const u8 a = u8(alpha < 0.0f ? 0.0f : alpha * 255.0f + 0.5f);
            if (int(a) <= view.alphaRef) {
                continue;
            }
            if (view.frustum != nullptr) {
                // Half a block to spare, for the walk's sway.
                constexpr float kSlack = 0.5f;
                const float x0 = float(double(px) - frustumX);
                const float z0 = float(double(pz) - frustumZ);
                const Vec3 low{x0 - kSlack, float(ey - radius) - kSlack, z0 - kSlack};
                const Vec3 high{x0 + 1.0f + kSlack, float(ey + radius) + kSlack,
                                z0 + 1.0f + kSlack};
                if (!view.frustum->testBox(low, high)) {
                    continue;
                }
            }

            int top = world.precipitationHeight(px, pz);  // `World.d(II)I`
            if (top < 0) top = 0;
            int y0 = ey - radius;
            int y1 = ey + radius;
            if (y0 < top) y0 = top;
            if (y1 < top) y1 = top;
            if (y0 == y1) {
                continue;
            }

            // The jar's int arithmetic wraps; do it unsigned and cast back.
            const u32 hash = u32(px) * u32(px) * 3121u + u32(px) * 45238971u
                             + u32(pz) * u32(pz) * 418711u + u32(pz) * 13761u;
            random.setSeed(i64(i32(hash)));

            const float n21 = float(view.ticks) + view.partial;
            const float n22 = (float(view.ticks & 511) + view.partial) / 512.0f;
            const float n23 = random.nextFloat() + n21 * 0.01f * float(random.nextGaussian());
            const float n24 = random.nextFloat() + n21 * float(random.nextGaussian()) * 0.001f;

            // `World.getLightBrightness(x, 128, z)`: the sky at the top of the world.
            const float brightness = world::lightBrightness(world.lightValue(px, 128, pz));
            const u8 grey = u8(brightness * 255.0f + 0.5f);

            // Whole repeats of the texture removed, so the coordinates fit.
            const float shiftU = std::floor(n23);
            auto vOf = [&](int y) { return float(y) * kScale / 8.0f + n22 * kScale + n24; };
            const float shiftV = std::floor(vOf(y0));

            if (flakeRoom > 0 && dist * float(radius) < kSnowFlakeDistance) {
                Column column;
                column.x = double(px) - view.originX;
                column.z = double(pz) - view.originZ;
                column.y0 = double(y0) - view.originY;
                column.y1 = double(y1) - view.originY;
                column.u0 = n23 - shiftU;
                column.v0 = vOf(y0) - shiftV;
                column.grey = grey;
                column.alpha = a;
                const int written = buildFlakes(column, view, out + count, flakeRoom);
                if (written >= 0) {
                    count += written;
                    flakeRoom -= written;
                    continue;
                }
            }

            struct Corner {
                int dx, dz;
                bool top;
            };
            static constexpr Corner kCorners[8] = {
                {0, 0, false}, {1, 1, false}, {1, 1, true}, {0, 0, true},
                {0, 1, false}, {1, 0, false}, {1, 0, true}, {0, 1, true},
            };
            for (const Corner& c : kCorners) {
                const int y = c.top ? y1 : y0;
                const float u = float(c.dx) * kScale + n23 - shiftU;
                const float v = vOf(y) - shiftV;
                mesh::DetailVertex& vert = out[count++];
                vert.x = toUnits(double(px + c.dx) - view.originX);
                vert.y = toUnits(double(y) - view.originY);
                vert.z = toUnits(double(pz + c.dz) - view.originZ);
                vert.face = 0;
                vert.u = i16(u * kSnowUvUnitsPerTexture + 0.5f);
                vert.v = i16(v * kSnowUvUnitsPerTexture + 0.5f);
                vert.r = grey;
                vert.g = grey;
                vert.b = grey;
                vert.light = a;
            }
        }
    }
    return count;
}

}  // namespace mc::render
