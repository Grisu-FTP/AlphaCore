// See map_model.hpp.

#include "core/map/map_model.hpp"

#include "core/diag/section_timer.hpp"
#include "core/util/math.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>

namespace mc::map {

namespace {

// Ground nobody has looked at. a1.1.2's GUI panel shadow, so the unexplored part of the
// map reads as the page it is drawn on rather than as a hole.
constexpr MapPixel kUnexplored = rgb565(58, 58, 62);
// The 128-block grid, which is the claim "this lines up with later versions' maps" made
// visible.
constexpr MapPixel kTileGrid = rgb565(120, 60, 60);
constexpr MapPixel kMarkerFill = rgb565(255, 255, 255);
constexpr MapPixel kMarkerOutline = rgb565(0, 0, 0);
constexpr MapPixel kMarkerNone = rgb565(255, 0, 255);  // a colour nothing in the arrow has
constexpr float kMarkerLength = 11.0f;
constexpr int kMarkerCentre = MapModel::kMarkerEdge / 2;
// How finely the arrow is placed inside a pixel.
constexpr int kMarkerParts = 4;

// How much further than the view the picture reaches, in its own pixels. At a walk that
// is seven seconds, and at the stick's fastest scroll a fifth of one.
constexpr int kMargin = 32;
// **Ground that came in, or was dug up, waits this long for more of it**: while a map
// fills there is something new every frame, and each of those would be the whole picture
// again.
constexpr u64 kContentMicros = 100000;

// How long a frame may spend sampling, and the larger allowance a cold map gets until it
// has caught up once. The clock is read *after* each chunk, so a frame always samples at
// least one: the queue can fall behind, it cannot stall.
constexpr u64 kSampleMicros = 1200;
constexpr u64 kPrimeMicros = 6000;

// At zoom -1 the picture and its margin are some 1,850 chunks, and a store that cannot
// hold the window thrashes rather than degrading: the ring walk touches the middle first,
// so the least recently used entry would be the ground under the player. 4,096 is 6 MB.
constexpr int kStoreChunks = 4096;

i32 chunkOf(double block)
{
    return floorDiv(i32(std::floor(block)), kChunkPixels);
}

}  // namespace

bool MapModel::configure(int width, int height)
{
    if (width <= 0 || height <= 0 || (width == width_ && height == height_)) {
        return false;
    }
    shutdown();
    width_ = width;
    height_ = height;
    pixels_.assign(usize(pictureWidth()) * usize(pictureHeight()), kUnexplored);
    store_.setCapacity(kStoreChunks);
    // A whole cold window with room to spare; an overflow is recovered from by a resync
    // rather than being a lost chunk for ever.
    pending_.setCapacity(kStoreChunks);
    return true;
}

void MapModel::shutdown()
{
    width_ = height_ = 0;
    pixels_.clear();
    placed_ = drawn_ = false;
    shown_ = Signature{};
    markerShown_ = Marker{};
}

int MapModel::pictureWidth() const
{
    return width_ > 0 ? width_ + 2 * kMargin : 0;
}

int MapModel::pictureHeight() const
{
    return height_ > 0 ? height_ + 2 * kMargin : 0;
}

void MapModel::reset()
{
    store_.clear();
    pending_.clear();
    fetch_.reset();
    shown_ = Signature{};
    primed_ = resync_ = touched_ = placed_ = false;
    lastDrawMicros_ = 0;
    controls_.clearPan();
}

void MapModel::setPalette(const texture::AtlasImage& atlas)
{
    buildMapPalette(atlas, &palette_);
    // Every patch in the store was drawn in the old pack's colours, and nothing about the
    // player has moved to say so.
    ++stamp_;
}

// Centred on where the player is, so the arrow sits in the middle and the ground scrolls
// under it, a pixel at a time. **Everything that asks where the map is looking comes
// through here**, which is what makes the pan one addition.
MapView MapModel::viewFor(const At& at) const
{
    return mapViewAround(at.x + controls_.panX(), at.z + controls_.panZ(), width_, height_,
                         controls_.zoom());
}

void MapModel::follow(const At& at)
{
    const MapView view = viewFor(at);
    int x = 0, y = 0;
    if (!placed_ || !mapViewIn(picture_, view, &x, &y)) {
        picture_ = mapPictureFor(view, kMargin);
        placed_ = true;
    }
}

void MapModel::centre(const At& at, i32* blockX, i32* blockZ) const
{
    *blockX = i32(std::floor(at.x + controls_.panX()));
    *blockZ = i32(std::floor(at.z + controls_.panZ()));
}

bool MapModel::sampleOne(render::WorldStreamer& world, i32 chunkX, i32 chunkZ,
                         MapChunkSample* scratch)
{
    // Zero is a column the streamer does not hold. A sample of ground that is no longer
    // resident stays as it was: it is the last true thing anyone knew about that chunk.
    const u32 serial = world.columnBlockSerial(chunkX, chunkZ);
    if (serial == 0) {
        return false;
    }
    if (store_.find(chunkX, chunkZ) != nullptr && serial == store_.sampleSerial(chunkX, chunkZ)) {
        return false;
    }
    const world::ChunkColumn* column = world.residentColumn(chunkX, chunkZ);
    if (column == nullptr) {
        return false;
    }
    sampleChunk(*column, scratch);
    store_.store(chunkX, chunkZ, *scratch, serial);
    return true;
}

void MapModel::update(render::WorldStreamer& world, const At& at)
{
    if (width_ <= 0) {
        return;
    }
    const u64 began = clock_();
    follow(at);

    // Keeping what is on screen alive costs a lookup per chunk of the picture, so it
    // happens when that has others in it rather than every frame.
    const MapChunkRange range = mapChunkRange(picture_);
    const bool moved = !touched_ || range != range_;
    range_ = range;
    touched_ = true;

    // **The world's own list of what it wrote into.** This is the whole of "the map
    // follows the world", and it is a pop per changed chunk rather than a lookup per
    // visible one: a lake draining for a minute puts two coordinates here.
    resync_ = world.changedColumnsOverflowed() || resync_;
    i32 chunkX = 0, chunkZ = 0;
    while (world.takeChangedColumn(&chunkX, &chunkZ)) {
        if (range.contains(chunkX, chunkZ) || store_.find(chunkX, chunkZ) != nullptr) {
            pending_.push(chunkX, chunkZ);
        }
    }

    // **And the ground the map has never had.**
    if (moved || resync_) {
        forEachMapChunk(range, [&](i32 x, i32 z) {
            const bool held = moved ? store_.touch(x, z) : store_.find(x, z) != nullptr;
            // The second half is the fallback, and only ever that: asking the streamer
            // about a chunk the map holds is what the change list makes unnecessary.
            if (!held || (resync_ && world.columnBlockSerial(x, z) != store_.sampleSerial(x, z))) {
                pending_.push(x, z);
            }
        });
    }
    resync_ = pending_.overflowed();

    // Whatever is on the queue, for as long as the frame can spare.
    const u64 allowance = primed_ ? kSampleMicros : kPrimeMicros;
    MapChunkSample scratch;
    bool tookAny = false;
    while (pending_.pop(&chunkX, &chunkZ)) {
        MC_SECTION("map.sampleChunk");
        tookAny = sampleOne(world, chunkX, chunkZ, &scratch) || tookAny;
        if (clock_() - began >= allowance) {
            break;
        }
    }
    // **The cold start ends when a frame finds nothing to take**, not when the window is
    // full: the map reaches further than a short render distance does, so waiting for
    // every chunk would leave the burst allowance on for ever.
    if (!tookAny) {
        primed_ = true;
    }
}

void MapModel::fetch(net::pad::ScreenClient& screen, const render::WorldStreamer& world,
                     const At& at, int distance, u32 nowMs)
{
    if (width_ <= 0) {
        return;
    }
    follow(at);
    for (const net::pad::MapChunk& chunk : screen.mapChunks()) {
        fetch_.answered(chunk.at, chunk.found);
        // **Serial 0, which no column has**: should the world come this way after all,
        // what is in it takes this one's place (`sampleOne`).
        if (chunk.found && world.columnBlockSerial(chunk.at.x, chunk.at.z) == 0) {
            store_.store(chunk.at.x, chunk.at.z, chunk.sample, 0);
        }
    }
    screen.mapChunks().clear();

    struct Coming {
        const render::WorldStreamer& world;
        i32 x, z;
        int distance;
    } coming{world, chunkOf(at.x), chunkOf(at.z), distance};
    ChunkAt wanted[MapFetch::kOutstanding];
    const int count = fetch_.pick(
        picture_, store_,
        [](void* ctx, i32 x, i32 z) {
            const Coming& c = *static_cast<const Coming*>(ctx);
            return (std::abs(x - c.x) <= c.distance && std::abs(z - c.z) <= c.distance)
                   || c.world.columnBlockSerial(x, z) != 0;
        },
        &coming, nowMs, wanted);
    if (count > 0) {
        screen.askMap(wanted, count);
    }
}

MapModel::Changed MapModel::refresh(const At& at)
{
    Changed changed;
    if (width_ <= 0) {
        return changed;
    }
    follow(at);
    const MapView view = viewFor(at);
    mapViewIn(picture_, view, &viewX_, &viewY_);  // `follow` has made it so
    changed.marker = refreshMarker(at, view);

    if (grid_ != controls_.grid()) {
        // Every patch drawn so far has the old grid in its pixels.
        grid_ = controls_.grid();
        ++stamp_;
    }
    Signature now;
    now.originX = picture_.originBlockX;
    now.originZ = picture_.originBlockZ;
    now.stored = store_.stats().stored;
    now.zoom = controls_.zoom();
    now.stamp = stamp_;
    now.valid = true;
    const u64 before = clock_();
    if (now.samePlace(shown_)
        && (now.stored == shown_.stored || before - drawnAt_ < kContentMicros)) {
        return changed;
    }
    shown_ = now;
    drawnAt_ = before;

    MapStyle style;
    style.unexplored = kUnexplored;
    controls_.applyTo(&style, kTileGrid);
    // Refreshing draws the patches that went stale, and the copy, which is most of what a
    // redraw costs, is the rest.
    {
        MC_SECTION("map.refreshPatches");
        refreshMapWindow(store_, palette_, picture_, style, stamp_);
    }
    {
        MC_SECTION("map.render");
        renderMapWindow(store_, picture_, style, MapSurface{pixels_.data(), 1, picture_.width});
    }
    lastDrawMicros_ = u32(clock_() - before);
    drawn_ = changed.picture = true;
    return changed;
}

bool MapModel::refreshMarker(const At& at, const MapView& view)
{
    const double x = mapPixelOf(at.x, controls_.zoom()) - double(view.left);
    const double y = mapPixelOf(at.z, controls_.zoom()) - double(view.top);
    markerX_ = int(std::floor(x));
    markerY_ = int(std::floor(y));
    Marker now;
    now.yawStep = yawStep(at.yaw);
    now.partX = int((x - double(markerX_)) * kMarkerParts);
    now.partZ = int((y - double(markerY_)) * kMarkerParts);
    if (now == markerShown_) {
        return false;
    }
    markerShown_ = now;
    std::fill(std::begin(marker_), std::end(marker_), kMarkerNone);
    MapWindow window;
    window.width = window.height = kMarkerEdge;
    drawMarker(MapSurface{marker_, 1, kMarkerEdge}, window,
               kMarkerCentre + double(now.partX) / kMarkerParts,
               kMarkerCentre + double(now.partZ) / kMarkerParts, yawFromStep(now.yawStep),
               kMarkerLength, kMarkerFill, kMarkerOutline);
    return true;
}

void MapModel::pictureRow(int y, u8* rgba) const
{
    const int wide = pictureWidth();
    const MapPixel* in = &pixels_[usize(y) * usize(wide)];
    for (int x = 0; x < wide; ++x, rgba += 4) {
        // The top bits repeated into the low ones, so white stays white. Opaque
        // everywhere: unexplored ground is a colour, not a hole.
        const int r = (in[x] >> 11) & 0x1F, g = (in[x] >> 5) & 0x3F, b = in[x] & 0x1F;
        rgba[0] = u8((r << 3) | (r >> 2));
        rgba[1] = u8((g << 2) | (g >> 4));
        rgba[2] = u8((b << 3) | (b >> 2));
        rgba[3] = 255;
    }
}

void MapModel::markerRow(int y, u8* rgba) const
{
    const MapPixel* in = &marker_[y * kMarkerEdge];
    for (int x = 0; x < kMarkerEdge; ++x, rgba += 4) {
        rgba[0] = rgba[1] = rgba[2] = in[x] == kMarkerFill ? 255 : 0;
        rgba[3] = in[x] == kMarkerNone ? 0 : 255;
    }
}

bool MapModel::pictureQuad(Quad* out) const
{
    *out = Quad{0, 0, width_, height_, viewX_, viewY_};
    return drawn_;
}

bool MapModel::markerQuad(Quad* out) const
{
    const int cornerX = markerX_ - kMarkerCentre, cornerY = markerY_ - kMarkerCentre;
    const int west = std::max(cornerX, 0), north = std::max(cornerY, 0);
    const int east = std::min(cornerX + kMarkerEdge, width_);
    const int south = std::min(cornerY + kMarkerEdge, height_);
    *out = Quad{west, north, east - west, south - north, west - cornerX, north - cornerY};
    return drawn_ && west < east && north < south;
}

}  // namespace mc::map
