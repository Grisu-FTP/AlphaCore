#pragma once

// **What a gamepad with a screen is sent**, beside the buttons it sends back
// (core/net/pad_link.hpp): the world as a guest gets it, the view through the
// host's eyes, the GUI, and the GUI's textures.
//
// Five channels on one port, told apart by the first bytes of each datagram:
//
//   View      unreliable, every frame     core/net/view_state.hpp
//   Ui        the newest, whole           core/net/ui_stream.hpp in a frame_stream
//   Textures  reliable and in order       a `link::Peer`, for the panoramas too
//   World     reliable and in order       a `link::Peer` of its own
//   Map       asked for, and asked again  a chunk of the map, for ground the
//                                         world is not sent as far as
//
// **So nothing waits for something else**: a burst of chunks does not hold up
// the hotbar, and the camera waits for nobody.
//
// `PadHost` tells the gamepad which screen and which world it is getting
// (`State::screen`, `State::world`). A datagram from another is dropped, so
// either can begin again without the two ends agreeing on when.

#include "core/net/frame_stream.hpp"
#include "core/net/link.hpp"
#include "core/net/ui_stream.hpp"
#include "core/map/map_sample.hpp"
#include "core/net/view_state.hpp"
#include "core/util/types.hpp"

#include <memory>
#include <vector>

namespace mc::net::pad {

// channel, screen, world
inline constexpr usize kScreenHeader = 4;
inline constexpr usize kMaxScreenDatagram = link::kMaxDatagram + kScreenHeader;

// **Chunks and textures together, for all gamepads, in one `pump`.** Some 1.3
// MB/s at sixty frames; more at once only overruns a buffer on the way.
inline constexpr int kBulkPerPump = 16;
// So many of those are the map's, when it has any: each is one chunk.
inline constexpr int kMapPerPump = 4;
// How many chunks of the map a gamepad may ask for in one go, and how many the
// host keeps in mind for it. What is past that is asked for again.
inline constexpr int kMaxMapAsk = 64;

// A chunk of the map, or the word that there is none there.
struct MapChunk {
    map::ChunkAt at;
    bool found = false;
    map::MapChunkSample sample;
};

// **The worlds of the list, as the table each of them stands on**
// (core/preview/panorama_share.hpp): so many tiles, and so many worlds a gamepad
// keeps. The one that has been there longest gives way to a new one, at both ends
// alike, so the host always knows what is still there.
inline constexpr int kPanoramaTiles = 9;
inline constexpr int kPanoramasKept = 8;
struct PanoramaWorld {
    u16 id = 0;
    FrameBytes tiles[kPanoramaTiles];  // null until it came
};

// **The host's end, for up to four gamepads.**
class ScreenHost {
public:
    static constexpr int kMax = 4;
    // **GUIs side by side**: gamepads need not all show the same one. What each
    // number means is the caller's.
    static constexpr int kPictures = 7;

    ScreenHost();

    // A gamepad at `node` gets a screen, from nothing. Returns its number, for
    // `State::screen`; never 0.
    u16 begin(int pad, u16 node);
    void end(int pad);
    bool active(int pad) const { return valid(pad) && pads_[pad] != nullptr; }
    u16 screen(int pad) const { return active(pad) ? pads_[pad]->screen : u16(0); }

    // Another world, or the same from the start: what is under way of the last is
    // forgotten. Returns its number, for `State::world`; never 0.
    u8 beginWorld(int pad);
    // False when the link is behind; the bytes are then still the caller's.
    bool sendWorld(int pad, const u8* data, usize size);

    // Which GUI it is sent, 0 to begin with. It keeps the one it has until there
    // is something of the other.
    void setPicture(int pad, int picture);

    // What `pad` is shown of the world: its own player's eyes.
    void setView(int pad, const ViewState& view);
    void clearView();
    // ...and for those that are sent `picture`. Null is nothing to send any more.
    void setUi(int picture, FrameBytes packed, u32 nowMs);
    // A version of a texture: `whole`, and `change` from version `from`, which is
    // null when there was none.
    void setTexture(u16 id, u16 serial, int width, int height, FrameBytes whole, u16 from,
                    FrameBytes change);
    void clearTextures();
    // **The panorama of `picture`**: whoever is sent that GUI gets what it lacks of
    // `tiles`, of which there are `kPanoramaTiles` and null is not there yet. After
    // the textures, which the GUI waits for; 0 is none.
    void setPanorama(int picture, u16 id, const FrameBytes* tiles);
    // **The pack the host's world is drawn in** (core/texture/pack_share.hpp), for
    // every gamepad: after the textures and the tables, once each. `id` is another
    // for each pack and never 0; one that changes while it is on its way starts that
    // one over. Null is nothing to send.
    void setPack(u32 id, FrameBytes blob);

    // **The chunks of the map `pad` waits for**, the first asked first: null when
    // there is none, or while what it was answered has not gone out yet.
    const map::ChunkAt* mapAsk(int pad) const;
    void dropMapAsk(int pad);
    // `sample` is null for ground that is not there. Not sent again: one that is
    // lost is asked for again.
    void sendMap(int pad, map::ChunkAt at, const map::MapChunkSample* sample);

    // Datagrams in and out. Anything that is not from a gamepad with a screen is
    // dropped. `bulk` is how many may carry textures and chunks: 0 sends what is
    // looked at and nothing else, for a second go in the same frame.
    void pump(u32 nowMs, link::Datagrams& datagrams, int bulk = kBulkPerPump);

    u32 rttMs(int pad) const { return active(pad) ? pads_[pad]->world.rttMs() : 0; }
    const FrameStats& uiStats(int pad) const { return pads_[pad]->ui.stats(); }

private:
    struct Texture {
        u16 id = 0;
        u16 serial = 0, from = 0;
        int width = 0, height = 0;
        FrameBytes whole, change;
    };
    struct Has {
        u16 id = 0;
        u16 serial = 0;
    };
    struct HasTiles {
        u16 id = 0;
        u16 tiles = 0;  // a bit each
    };
    struct Pad {
        u16 node = 0;
        u16 screen = 0;
        u8 worldNumber = 0;
        link::Peer world;
        link::Peer textures;
        FrameSender ui;
        std::vector<u8> view;
        bool viewFresh = false;
        int picture = 0;
        bool uiSent = false;
        std::vector<Has> has;
        FrameBytes sending;  // a texture on its way, and how far
        usize sent = 0;
        bool announced = false;
        Texture sendingWhat;
        bool sendingWhole = false;
        std::vector<HasTiles> tables;  // the one that came first, first
        FrameBytes tile;  // on its way, and how far
        u16 tileOf = 0;
        u8 tileAt = 0;
        usize tileSent = 0;
        bool tileAnnounced = false;
        std::vector<map::ChunkAt> mapAsked;
        std::vector<MapChunk> mapOut;
        u32 packHas = 0;  // the pack it has whole
        FrameBytes packOut;  // on its way, and how far
        u32 packOutId = 0;
        usize packSent = 0;
        bool packAnnounced = false;
    };

    bool valid(int pad) const { return pad >= 0 && pad < kMax; }
    static void hearMapAsk(Pad& pad, const u8* body, usize size);
    // False when the window is full.
    bool feedTextures(Pad& pad);
    // False while the window is full, as `feedTextures`.
    bool feedPanorama(Pad& pad);
    void feedPack(Pad& pad);
    // One datagram with its header. False when the radio would not have it.
    bool put(Pad& pad, u8 channel, u8 world, usize size, link::Datagrams& datagrams);

    std::unique_ptr<Pad> pads_[kMax];
    u16 nextScreen_ = 0;
    u8 nextWorld_ = 0;
    int turn_ = 0;
    std::vector<Texture> textures_;
    FrameBytes ui_[kPictures];
    PanoramaWorld panorama_;
    int panoramaPicture_ = -1;
    u32 packId_ = 0;
    FrameBytes pack_;
    std::vector<u8> frame_;
    std::vector<u8> body_;
};

// **The gamepad's end.**
class ScreenClient {
public:
    ScreenClient();

    // What `State` says. A number that changed starts that part over.
    void follow(u16 screen, u8 world, u32 nowMs);
    u16 screen() const { return screen_; }
    u8 world() const { return world_; }

    // One datagram from the host.
    void receive(const u8* data, usize size, u32 nowMs, u32 nowUs);
    // Once a frame, after the datagrams.
    void pump(u32 nowMs, link::Datagrams& datagrams, u16 node);

    const ViewPath& view() const { return view_; }

    // **The newest GUI whose textures are all here.** Goes up with each.
    u32 uiSerial() const { return uiSerial_; }
    const UiFrame& ui() const { return ui_; }
    // True once for each texture that is new or changed since it was last asked.
    bool takeTexture(u16* id, const UiImage** image);
    // The tiles that are here of a world's table, or null for one it has not.
    const PanoramaWorld* panorama(u16 id) const;
    // The host's pack, whole, and its number: 0 and null until one came, and again
    // for another screen.
    u32 packId() const { return packId_; }
    const FrameBytes& pack() const { return pack_; }
    // Its bytes are not needed once it is applied; the number stays.
    void releasePack() { pack_.reset(); }

    // The world's bytes since the last call.
    std::vector<u8>& worldBytes() { return worldBytes_; }

    // Asks for `count` chunks of this world's map, with the next `pump`; no more
    // than `kMaxMapAsk`. And what has come, until it is cleared; another world
    // clears it too.
    void askMap(const map::ChunkAt* chunks, int count);
    std::vector<MapChunk>& mapChunks() { return mapChunks_; }

private:
    struct Texture {
        u16 id = 0;
        u16 serial = 0;
        bool ready = false;
        bool fresh = false;
        UiImage image;
    };

    static void onWorld(void* ctx, link::Msg kind, const u8* body, usize size);
    static void onTexture(void* ctx, link::Msg kind, const u8* body, usize size);
    void onTile(link::Msg kind, const u8* body, usize size);
    void onPack(link::Msg kind, const u8* body, usize size);
    Texture* find(u16 id);
    void finishTexture();
    bool complete(const UiFrame& frame);
    void tryUi();

    u16 screen_ = 0;
    u8 world_ = 0;
    link::Peer worldPeer_;
    link::Peer texturePeer_;
    // **Something came, and has to be acknowledged now.** A `Peer` puts that on
    // what it sends anyway, and this end has nothing else to say.
    bool worldHeard_ = false, texturesHeard_ = false;
    FrameReceiver uiParts_;
    ViewPath view_;
    // **One GUI waits for its textures and the newest behind it.** With only the
    // newest, one that changes a texture faster than it arrives would always be
    // waiting and never be shown.
    UiFrame ui_, next_, later_;
    bool nextWaits_ = false, laterWaits_ = false;
    u32 uiSerial_ = 0;
    std::vector<std::unique_ptr<Texture>> textures_;
    // The texture that is arriving.
    u16 inId_ = 0, inSerial_ = 0;
    int inWidth_ = 0, inHeight_ = 0;
    bool inWhole_ = false;
    usize inSize_ = 0;
    std::vector<u8> in_;
    // ...and the tile, which a texture may come between.
    std::vector<PanoramaWorld> panoramas_;
    u16 tileOf_ = 0;
    u8 tileAt_ = 0;
    usize tileSize_ = 0;
    std::vector<u8> tileIn_;
    u32 packId_ = 0, packInId_ = 0;
    usize packSize_ = 0;
    std::vector<u8> packIn_;
    FrameBytes pack_;
    std::vector<u8> worldBytes_;
    std::vector<map::ChunkAt> mapWanted_;
    std::vector<MapChunk> mapChunks_;
    std::vector<u8> scratch_;
    std::vector<u8> frame_;
};

}  // namespace mc::net::pad
