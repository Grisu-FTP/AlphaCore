#pragma once

// **The host's world on a console that only watches it**: another console used
// as a gamepad, which draws what its player sees without playing
// (core/net/pad_screen.hpp). The columns, the blocks and everything alive come as
// they come to a guest, through the same `NetPlay`; the camera and the hand come
// with every frame in a `net::ViewState`.
//
// There is no player here, so there is nothing to predict, nothing to send and
// nothing that can be refused. What this keeps moving is what a guest's console
// would: the walk of each body toward where it was last said to be, the
// particles, the clock.
//
// The streamer is open on a remote world (`WorldStreamer::openRemote`) before
// this begins, and outlives it.

#include "core/gui/chat_log.hpp"
#include "core/net/local_channel.hpp"
#include "core/net/view_state.hpp"
#include "core/play/entities.hpp"
#include "core/play/local_player.hpp"
#include "core/play/net_play.hpp"
#include "core/render/chunk_renderer.hpp"
#include "core/render/world_streamer.hpp"

#include <vector>

namespace mc::play {

// The player's own body as it is drawn this frame, for who watches.
void describeBody(const net::RemotePlayer& self, float partial, net::ViewState* out);

class WatchPlay final : private LocalPlayer {
public:
    WatchPlay(render::WorldStreamer& streamer, render::ChunkRenderer& chunks);
    ~WatchPlay();
    WatchPlay(const WatchPlay&) = delete;
    WatchPlay& operator=(const WatchPlay&) = delete;

    // False when the thread that unpacks the columns would not start.
    bool begin();

    // What came over the link since the last call, in order. Emptied.
    void feed(std::vector<u8>* bytes);
    // Applies what has been unpacked. Before the streamer's update.
    void pump(const u8* fontWidths);
    // World ticks that are due. `view` is the newest one.
    void tick(const net::ViewState& view, int ticks);

    // What there is to draw. `view` is the one that is drawn with, which is
    // `net::ViewPath::at` and not quite the newest; `partial` is this console's
    // own, between two of its ticks.
    EntityScene scene(const net::ViewState& view, float partial);

    // There is ground where the host stands.
    bool placed() const { return net_.placed(); }
    int columns() const { return net_.columns(); }
    // The stream made no sense, or the thread gave up.
    bool closed() const { return net_.closed(); }

    // **What the one who is watched wears**, a skin page or null, and a number that
    // changes with it.
    const u8* skin() const;
    u32 skinRevision() const;

private:
    // ---- LocalPlayer: nobody ---------------------------------------------
    const entity::PlayerBody& body() const override { return body_; }
    void teleportTo(double x, double feetY, double z) override;
    float yaw() const override { return 0.0f; }
    float pitch() const override { return 0.0f; }
    void faceTowards(float, float) override {}
    item::Inventory& editableInventory() override { return inventory_; }
    void noteInventoryEdited() override {}

    const net::RemotePlayer* watched() const;
    void watch(i32 entityId);

    render::WorldStreamer& streamer_;
    render::ChunkRenderer& chunks_;
    net::LocalChannel channel_;
    NetPlay net_;
    Entities entities_;
    entity::PlayerBody body_;
    item::Inventory inventory_;
    gui::ChatLog chat_;
    std::vector<u8> unsaid_;
    // Whose eyes these are (`ViewState::self`), and their body, for a camera outside it.
    i32 selfId_ = net::kFirstPlayerEntityId;
    net::RemotePlayer self_;
};

}  // namespace mc::play
