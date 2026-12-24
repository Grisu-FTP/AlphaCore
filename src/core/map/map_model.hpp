#pragma once

// **A map that is a texture**: when to sample the ground, when to draw the picture again,
// and which part of it is on the screen. A port gives it a clock, copies the rows it is
// handed into two textures and draws two quads.
//
// **The picture is larger than what is seen of it** (map_scroll.hpp), and the player's
// arrow is a picture of its own: walking, scrolling and turning move two quads, and the
// big one is drawn and uploaded again only when the view leaves it or the ground in it
// has changed.
//
// Ground is found in three ways: the world's own list of columns it wrote into, a walk
// outward from the player for what the map has never had, and, for a console that shows
// another's world, a question to that one (`fetch`).
//
// One picture pixel is one GUI pixel. The 3DS draws its map straight into a framebuffer
// and has a painter of its own (map_painter.hpp).

#include "core/map/map_controls.hpp"
#include "core/map/map_fetch.hpp"
#include "core/map/map_palette.hpp"
#include "core/map/map_render.hpp"
#include "core/map/map_rings.hpp"
#include "core/map/map_sample.hpp"
#include "core/map/map_scroll.hpp"
#include "core/map/map_store.hpp"
#include "core/net/pad_screen.hpp"
#include "core/render/world_streamer.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/util/chunk_queue.hpp"
#include "core/util/types.hpp"

#include <vector>

namespace mc::map {

class MapModel {
public:
    // The arrow's picture: room for it and its outline at any angle about the middle.
    static constexpr int kMarkerEdge = 28;

    // Where the map is about: a player, or whoever is being watched.
    struct At {
        double x = 0.0, z = 0.0;
        float yaw = 0.0f;  // degrees
    };
    // Part of a picture and where in the view it goes, in pixels.
    struct Quad {
        int x = 0, y = 0, width = 0, height = 0;
        int u = 0, v = 0;
    };
    // Microseconds of any clock that only goes forward.
    using Clock = u64 (*)();

    explicit MapModel(Clock clock) : clock_(clock) {}

    // What is seen of the picture. True when that made a picture of another size, whose
    // textures the port then owes.
    bool configure(int width, int height);
    void shutdown();
    int width() const { return width_; }
    int height() const { return height_; }
    int pictureWidth() const;
    int pictureHeight() const;

    // A different world: everything remembered belongs to the old one.
    void reset();
    // The colours, from the atlas the world is drawn with. Again whenever the pack
    // changes, which is why the store holds block ids rather than colours.
    void setPalette(const texture::AtlasImage& atlas);

    MapControls& controls() { return controls_; }
    const MapControls& controls() const { return controls_; }

    // Once a frame, after the world tick and before the draw. Nothing in the game waits
    // for it: it takes what the world changed and spends a slice of the frame on it.
    void update(render::WorldStreamer& world, const At& at);
    // **The ground that is not coming with the world**: takes in what the other console
    // answered and asks for what the picture still lacks. `distance` is how far around
    // `at` the world is sent, in chunks. After `update`.
    void fetch(net::pad::ScreenClient& screen, const render::WorldStreamer& world, const At& at,
               int distance, u32 nowMs);

    // Draws what has to be drawn again. Most frames that is nothing, and ground that
    // changed waits for more to change with it.
    struct Changed {
        bool picture = false;
        bool marker = false;
    };
    Changed refresh(const At& at);
    // The rows to upload after it, RGBA8.
    void pictureRow(int y, u8* rgba) const;
    void markerRow(int y, u8* rgba) const;

    // What to draw, **as the last `refresh` left it**: a page may be laid out with one
    // camera and the map follow another. False when there is nothing to draw; the arrow
    // is cut off where the view ends, for scrolled, the player may be past it.
    bool pictureQuad(Quad* out) const;
    bool markerQuad(Quad* out) const;

    // The middle of the view in blocks, which is the player unless it is scrolled.
    void centre(const At& at, i32* blockX, i32* blockZ) const;

    // What the last redraw cost, without its upload.
    u32 lastDrawMicros() const { return lastDrawMicros_; }
    u32 stored() const { return store_.stats().stored; }

private:
    // What the picture was last drawn of.
    struct Signature {
        i32 originX = 0, originZ = 0;
        u32 stored = 0;
        int zoom = 0;
        u32 stamp = 0;
        bool valid = false;

        // All but the ground itself.
        bool samePlace(const Signature& o) const
        {
            return valid && o.valid && originX == o.originX && originZ == o.originZ
                   && zoom == o.zoom && stamp == o.stamp;
        }
    };
    // ...and the arrow: which way, and where in its pixel.
    struct Marker {
        int yawStep = -1;
        int partX = 0, partZ = 0;

        bool operator==(const Marker& o) const
        {
            return yawStep == o.yawStep && partX == o.partX && partZ == o.partZ;
        }
    };

    MapView viewFor(const At& at) const;
    // Makes `picture_` one that has the view in it.
    void follow(const At& at);
    bool refreshMarker(const At& at, const MapView& view);
    // One chunk, if the streamer can answer for it and the store's sample is out of date.
    bool sampleOne(render::WorldStreamer& world, i32 chunkX, i32 chunkZ,
                   MapChunkSample* scratch);

    Clock clock_;
    MapControls controls_;
    MapStore store_;
    MapPalette palette_;
    ChunkQueue pending_;
    MapFetch fetch_;

    // What the picture is of. Everything that asks for ground asks for all of it, so the
    // margin is there before it is scrolled to.
    MapWindow picture_;
    bool placed_ = false;
    std::vector<MapPixel> pixels_;
    Signature shown_;
    u64 drawnAt_ = 0;
    bool drawn_ = false;
    MapControls::Grid grid_ = MapControls::Grid::None;  // what the patches were drawn with
    u32 stamp_ = 1;

    MapPixel marker_[kMarkerEdge * kMarkerEdge] = {};
    Marker markerShown_;
    int markerX_ = 0, markerY_ = 0;  // the pixel of the view its middle is in

    int width_ = 0, height_ = 0;
    int viewX_ = 0, viewY_ = 0;  // where in the picture the view is

    bool primed_ = false;
    bool resync_ = false;
    // The chunks the picture was last looked through for.
    bool touched_ = false;
    MapChunkRange range_;
    u32 lastDrawMicros_ = 0;
};

}  // namespace mc::map
